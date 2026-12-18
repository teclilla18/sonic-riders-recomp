package main

import (
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/binary"
	"net/netip"
	"sort"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

// Limits (see docs/notes/online-relay.md "Rules the server enforces").
type Limits struct {
	MaxSessions     int
	MaxRooms        int
	SessionsPerIP   int
	PrePerSecond    float64 // packets/s from an address without a session
	PacketsPerSec   float64 // per session
	BytesPerSec     float64 // per session
	SessionTimeout  time.Duration
	KeepaliveSecond int
	SearchTimeout   time.Duration
}

// A room's host sends every guest one input packet a frame (60/s) plus resends while it waits (at most every
// 15 ms), and pings four times a second; each packet is at most maxPayload bytes after the seat mask. The
// per-session limits are sized for that from maxSeats, so the host of a full room is never refused (a fixed
// 240 packets/s and 64 KB/s refused a 4-player host once its packets grew with a long round trip).
const hostPacketsPerGuest = 130 // per second: 60 frames + up to 66 resends (every 15 ms while waiting) + 4 pings

func DefaultLimits() Limits {
	guests := float64(maxSeats - 1)
	return Limits{MaxSessions: 2000, MaxRooms: 600, SessionsPerIP: 16, PrePerSecond: 30,
		PacketsPerSec: guests * hostPacketsPerGuest, BytesPerSec: guests * hostPacketsPerGuest * (maxPayload + 64),
		SessionTimeout: 20 * time.Second, KeepaliveSecond: 5, SearchTimeout: 60 * time.Second}
}

type bucket struct {
	tokens float64
	last   time.Time
}

// take refills at rate per second up to burst (one second's worth) and spends cost.
func (b *bucket) take(now time.Time, rate, cost float64) bool {
	if b.last.IsZero() {
		b.tokens = rate
	} else {
		b.tokens += now.Sub(b.last).Seconds() * rate
		if b.tokens > rate {
			b.tokens = rate
		}
	}
	b.last = now
	if b.tokens < cost {
		return false
	}
	b.tokens -= cost
	return true
}

// Wrong private codes allowed per minute: with 10 random digits, guessing a room this way takes centuries.
const (
	badCodesPerMinute   = 5
	badCodesPerIPMinute = 20
)

type badCount struct {
	n     int
	since time.Time
}

type Session struct {
	token    uint64
	addr     netip.AddrPort
	id       [16]byte
	name     string
	compat   uint64
	build    string
	platform byte
	last     time.Time
	room     *Room
	seat     int
	ready    bool
	rttMs    int
	search   time.Time // non-zero while looking for a quick race
	badCodes int       // wrong private codes since badSince (badCodesPerMinute)
	badSince time.Time
	pkts     bucket
	bytes    bucket

	joinNotices bool
	roomChat    bool
	lastChat    time.Time

	partyReturn  bool
	directLinks  bool // HELLO capability 8: receives PEERS
	returning    bool
	resumedWith  uint64
	returnNotice time.Time
}

const (
	roomOpen            = 0
	roomRacing          = 1
	roomReturning       = 2
	partyReturnTimeout  = 90 * time.Second
	joinRequestCooldown = 90 * time.Second
)

type Room struct {
	id      uint32
	code    string // private rooms only
	public  bool
	seats   int
	rules   uint32
	name    string
	compat  uint64
	build   string
	state   byte
	members [maxSeats]*Session

	returnUntil time.Time
	directKey   uint64 // random per room: proves a direct packet comes from a member (PEERS)
}

func (r *Room) count() int {
	n := 0
	for _, m := range r.members {
		if m != nil {
			n++
		}
	}
	return n
}

func (r *Room) host() *Session { return r.members[0] }

type Counts struct {
	PlayersOnline int `json:"players_online"`
	PublicRooms   int `json:"public_rooms"`
	PlayersRacing int `json:"players_racing"`
	RacesToday    int `json:"races_today"`
}

// Server is the whole lobby + relay state. It is used from one goroutine (the packet loop); Counts are copied out.
type Server struct {
	lim       Limits
	send      func(to netip.AddrPort, b []byte)
	sessions  map[uint64]*Session
	byAddr    map[netip.AddrPort]*Session
	perIP     map[netip.Addr]int
	pre       map[netip.AddrPort]*bucket
	rooms     map[uint32]*Room
	codes     map[string]*Room
	keys      [2][]byte // cookie keys: current, previous
	keyAt     time.Time
	day       int
	raceToday int
	nextRoom  uint32
	badIP     map[netip.Addr]*badCount        // wrong private codes per internet address (homes share one)
	dropped   uint64                          // packets refused by limits or validation (logged as a count only)
	Debug     func(why string, t byte, n int) // tests and -debug: why a packet was refused (no addresses)

	lastJoinRequest map[[16]byte]time.Time // keyed by player ID so reconnecting keeps the cooldown
}

func NewServer(lim Limits, send func(netip.AddrPort, []byte)) *Server {
	s := &Server{lim: lim, send: send, sessions: map[uint64]*Session{}, byAddr: map[netip.AddrPort]*Session{},
		perIP: map[netip.Addr]int{}, pre: map[netip.AddrPort]*bucket{}, rooms: map[uint32]*Room{},
		codes: map[string]*Room{}, nextRoom: 1, badIP: map[netip.Addr]*badCount{},
		lastJoinRequest: map[[16]byte]time.Time{}}
	s.keys[0], s.keys[1] = randBytes(32), randBytes(32)
	return s
}

func randBytes(n int) []byte {
	b := make([]byte, n)
	if _, err := rand.Read(b); err != nil {
		panic(err)
	}
	return b
}

func randU64() uint64 { return binary.LittleEndian.Uint64(randBytes(8)) }

func (s *Server) refuse(why string, p []byte) {
	s.dropped++
	if s.Debug != nil {
		t := byte(0)
		if len(p) > 3 {
			t = p[3]
		}
		s.Debug(why, t, len(p))
	}
}

func (s *Server) cookie(key []byte, a netip.AddrPort, minute int64) []byte {
	m := hmac.New(sha256.New, key)
	ab, _ := a.MarshalBinary()
	m.Write(ab)
	var t [8]byte
	binary.LittleEndian.PutUint64(t[:], uint64(minute))
	m.Write(t[:])
	return m.Sum(nil)[:cookieSize]
}

func (s *Server) cookieOK(c []byte, a netip.AddrPort, now time.Time) bool {
	min := now.Unix() / 60
	for _, k := range s.keys {
		for _, m := range []int64{min, min - 1} {
			if hmac.Equal(c, s.cookie(k, a, m)) {
				return true
			}
		}
	}
	return false
}

func (s *Server) Counts() Counts {
	c := Counts{PlayersOnline: len(s.sessions), RacesToday: s.raceToday}
	for _, r := range s.rooms {
		if r.state == roomRacing {
			c.PlayersRacing += r.count()
		} else if r.state == roomOpen && r.public && r.count() < r.seats {
			c.PublicRooms++
		}
	}
	return c
}

func (s *Server) countsBody(w *writer) *writer {
	c := s.Counts()
	return w.u32(uint32(c.PlayersOnline)).u32(uint32(c.PublicRooms)).u32(uint32(c.PlayersRacing)).u32(uint32(c.RacesToday))
}

func (s *Server) sendErr(to netip.AddrPort, code uint16, text string) {
	w := newPacket(tError).u16(code)
	w.raw([]byte(text))
	s.send(to, w.b)
}

// Handle takes one datagram. Everything a client can send goes through here.
func (s *Server) Handle(p []byte, from netip.AddrPort, now time.Time) {
	if len(p) < headerSize || p[0] != 'R' || p[1] != 'R' || p[2] != protoVersion {
		s.refuse("bad header", p)
		return
	}
	t := p[3]
	if t == tHello {
		s.hello(p, from, now)
		return
	}
	if len(p) < headerSize+tokenSize {
		s.refuse("short", p)
		return
	}
	ss := s.sessions[binary.LittleEndian.Uint64(p[4:12])]
	if ss == nil || ss.addr != from {
		s.refuse("unknown token or wrong address", p)
		return
	}
	if !ss.pkts.take(now, s.lim.PacketsPerSec, 1) || !ss.bytes.take(now, s.lim.BytesPerSec, float64(len(p))) {
		s.refuse("rate limit", p)
		return
	}
	ss.last = now
	body := p[headerSize+tokenSize:]
	if ss.returning {
		// Retransmit the handoff on old race traffic. Do not relay it into the new lobby.
		s.notifyReturn(ss, now)
		return
	}
	switch t {
	case tKeepalive:
		if len(body) >= 2 {
			ss.rttMs = int(binary.LittleEndian.Uint16(body))
		}
		s.send(from, s.countsBody(newPacket(tCounts)).b)
		if ss.resumedWith != 0 && ss.room != nil && ss.room.state != roomRacing {
			s.sendRoom(ss.room, ss.seat, ss)
		}
	case tCreate:
		s.create(ss, body)
	case tList:
		s.list(ss, body)
	case tJoin:
		s.join(ss, body, now)
	case tJoinRequest:
		s.requestJoin(ss, body, now)
	case tChatSend:
		s.roomChat(ss, body, now)
	case tReturnRoom:
		s.returnRoom(ss, body, now)
	case tLeave:
		s.leave(ss, errHostLeft)
	case tReady:
		if ss.room != nil && len(body) >= 1 {
			ss.ready = body[0] != 0
			s.roomState(ss.room)
		}
	case tStart:
		s.start(ss, body, now)
	case tQuick:
		s.quick(ss, body, now)
	case tData:
		s.data(ss, body)
	case tPeers:
		s.peers(ss, body)
	default:
		s.refuse("unknown type", p)
	}
}

func (s *Server) hello(p []byte, from netip.AddrPort, now time.Time) {
	if len(p) != helloSize {
		s.refuse("hello size", p)
		return
	}
	b := s.pre[from]
	if b == nil {
		if len(s.pre) > 4*s.lim.MaxSessions {
			s.refuse("too many addresses", p)
			return
		}
		b = &bucket{}
		s.pre[from] = b
	}
	if !b.take(now, s.lim.PrePerSecond, 1) {
		s.refuse("hello rate", p)
		return
	}
	const off = headerSize
	compat := binary.LittleEndian.Uint64(p[off:])
	build := cleanName(p[off+8 : off+8+buildSize])
	var id [16]byte
	copy(id[:], p[off+8+buildSize:])
	name := cleanName(p[off+8+buildSize+16 : off+8+buildSize+16+nameSize])
	platform := p[off+8+buildSize+16+nameSize]
	const cookieOffset = off + 8 + buildSize + 16 + nameSize + 1
	ck := p[cookieOffset : cookieOffset+cookieSize]
	if !s.cookieOK(ck, from, now) {
		w := newPacket(tCookie).raw(s.cookie(s.keys[0], from, now.Unix()/60))
		s.send(from, w.b)
		return
	}
	capabilities := p[cookieOffset+cookieSize]
	resume := binary.LittleEndian.Uint64(p[cookieOffset+cookieSize+1:])
	if old := s.byAddr[from]; old != nil && resume != 0 && old.resumedWith == resume &&
		old.id == id && old.compat == compat {
		old.last = now
		s.welcome(old)
		return
	}
	var previous *Session
	if old := s.sessions[resume]; capabilities&4 != 0 && old != nil && old.returning &&
		old.id == id && old.compat == compat && now.Before(old.room.returnUntil) {
		previous = old
	}
	if old := s.byAddr[from]; old != nil { // the same address says hello again (the game restarted)
		if old != previous {
			if old.returning {
				s.sendErr(from, errBusy, "This player is already returning to a room.")
				return
			}
			s.drop(old)
		}
	}
	for _, o := range s.sessions { // the same player from a new address (a phone changed networks)
		if o.id == id {
			if o != previous {
				if o.returning {
					s.sendErr(from, errBusy, "This player is already returning to a room.")
					return
				}
				s.drop(o)
			}
			break
		}
	}
	sessionCount, ipCount := len(s.sessions), s.perIP[from.Addr()]
	if previous != nil {
		sessionCount--
		if previous.addr.Addr() == from.Addr() {
			ipCount--
		}
	}
	if sessionCount >= s.lim.MaxSessions || ipCount >= s.lim.SessionsPerIP {
		s.sendErr(from, errBusy, "The online server is full right now. Try again in a few minutes.")
		return
	}
	ss := &Session{token: randU64(), addr: from, id: id, name: name, compat: compat, build: build,
		platform: platform, last: now, joinNotices: capabilities&1 != 0, roomChat: capabilities&2 != 0,
		partyReturn: capabilities&4 != 0, directLinks: capabilities&directLinksCap != 0}
	for s.sessions[ss.token] != nil || ss.token == 0 {
		ss.token = randU64()
	}
	s.sessions[ss.token] = ss
	s.byAddr[from] = ss
	s.perIP[from.Addr()]++
	delete(s.pre, from)
	if previous != nil {
		s.forget(previous)
		ss.room, ss.seat, ss.name, ss.resumedWith = previous.room, previous.seat, previous.name, resume
		ss.room.members[ss.seat] = ss
	}
	s.welcome(ss)
	if previous != nil {
		s.finishReturn(ss.room, now)
	}
}

func (s *Server) welcome(ss *Session) {
	w := newPacket(tWelcome).u64(ss.token).u8(byte(s.lim.KeepaliveSecond))
	s.send(ss.addr, s.countsBody(w).b)
	if ss.room != nil {
		s.sendRoom(ss.room, ss.seat, ss)
	}
}

func (s *Server) drop(ss *Session) {
	s.leave(ss, errHostLeft)
	s.forget(ss)
}

func (s *Server) forget(ss *Session) {
	delete(s.sessions, ss.token)
	if s.byAddr[ss.addr] == ss {
		delete(s.byAddr, ss.addr)
	}
	if s.perIP[ss.addr.Addr()]--; s.perIP[ss.addr.Addr()] <= 0 {
		delete(s.perIP, ss.addr.Addr())
	}
}

func (s *Server) newCode() string {
	for {
		c := make([]byte, codeLen)
		for i := range c {
			for {
				v := randBytes(1)[0]
				if v < 250 { // no modulo bias
					c[i] = codeDigits[v%10]
					break
				}
			}
		}
		if s.codes[string(c)] == nil {
			return string(c)
		}
	}
}

func (s *Server) newRoom(host *Session, public bool, seats int, rules uint32, name string) *Room {
	r := &Room{id: s.nextRoom, public: public, seats: seats, rules: rules, name: name, compat: host.compat, build: host.build,
		directKey: randU64()}
	s.nextRoom++
	if s.nextRoom == 0 {
		s.nextRoom = 1
	}
	if !public {
		r.code = s.newCode()
		s.codes[r.code] = r
	}
	s.rooms[r.id] = r
	r.members[0] = host
	host.room, host.seat, host.ready, host.search = r, 0, false, time.Time{}
	return r
}

// CREATE: public u8, seats u8, rules u32, name (21)
func (s *Server) create(ss *Session, b []byte) {
	if len(b) != 2+4+nameSize || b[1] < 2 || b[1] > maxSeats {
		s.sendErr(ss.addr, errBadRequest, "That room could not be made.")
		return
	}
	if len(s.rooms) >= s.lim.MaxRooms {
		s.sendErr(ss.addr, errBusy, "The online server is full right now. Try again in a few minutes.")
		return
	}
	s.leave(ss, errHostLeft)
	r := s.newRoom(ss, b[0] != 0, int(b[1]), binary.LittleEndian.Uint32(b[2:]), cleanName(b[6:]))
	s.roomState(r)
}

// ROOM: id u32, code (10), seat u8, state u8, seats u8, rules u32, count u8, then per seat: used u8, ready u8,
// platform u8, name (21). Sent to every member whenever the room changes.
func (s *Server) roomState(r *Room) {
	for seat, m := range r.members {
		if m != nil && !m.returning {
			s.sendRoom(r, seat, m)
		}
	}
}

func (s *Server) sendRoom(r *Room, seat int, m *Session) {
	w := newPacket(tRoom).u32(r.id).str(r.code, codeLen+1).u8(byte(seat)).u8(r.state).u8(byte(r.seats)).u32(r.rules).u8(byte(r.count()))
	for _, o := range r.members {
		if o == nil {
			w.u8(0).u8(0).u8(0).str("", nameSize)
			continue
		}
		rd := byte(0)
		if o.ready {
			rd = 1
		}
		w.u8(1).u8(rd).u8(o.platform).str(o.name, nameSize)
	}
	if m.roomChat || m.partyReturn {
		flags := byte(0)
		if m.roomChat {
			flags |= roomChatFlag
		}
		if m.partyReturn && r.canReturn() {
			flags |= partyReturnFlag
		}
		w.u8(flags)
	}
	s.send(m.addr, w.b)
}

// LIST: page u8. ROOMS: total u16, page u8, n u8, then per room: id u32, host name (21), players u8, seats u8,
// state u8, same version u8, host ping ms u16. Public rooms only; the player's own version first, fullest first.
func (s *Server) list(ss *Session, b []byte) {
	page := 0
	if len(b) >= 1 {
		page = int(b[0])
	}
	var rs []*Room
	for _, r := range s.rooms {
		if r.public && r.host() != nil && r.state != roomReturning {
			rs = append(rs, r)
		}
	}
	sort.Slice(rs, func(i, j int) bool {
		a, c := rs[i], rs[j]
		if (a.compat == ss.compat) != (c.compat == ss.compat) {
			return a.compat == ss.compat
		}
		if (a.state == roomOpen) != (c.state == roomOpen) {
			return a.state == roomOpen
		}
		if a.count() != c.count() {
			return a.count() > c.count()
		}
		return a.id < c.id
	})
	from := page * roomsPerPage
	if from > len(rs) {
		from = len(rs)
	}
	to := from + roomsPerPage
	if to > len(rs) {
		to = len(rs)
	}
	w := newPacket(tRooms).u16(uint16(len(rs))).u8(byte(page)).u8(byte(to - from))
	for _, r := range rs[from:to] {
		same := byte(0)
		if r.compat == ss.compat {
			same = 1
		}
		state := r.state
		if state == roomRacing && r.host().joinNotices {
			state |= joinNoticeFlag
		}
		w.u32(r.id).str(r.host().name, nameSize).u8(byte(r.count())).u8(byte(r.seats)).u8(state).u8(same).u16(uint16(r.host().rttMs))
	}
	s.send(ss.addr, w.b)
}

// JOIN: kind u8 (0 = room id u32, 1 = code, 10 characters + 1)
func (s *Server) join(ss *Session, b []byte, now time.Time) {
	var r *Room
	switch {
	case len(b) == 5 && b[0] == 0:
		r = s.rooms[binary.LittleEndian.Uint32(b[1:])]
		if r != nil && !r.public {
			r = nil // a private room is only joined by its code
		}
	case len(b) == 1+codeLen+1 && b[0] == 1:
		if now.Sub(ss.badSince) > time.Minute {
			ss.badCodes, ss.badSince = 0, now
		}
		ip := s.badIP[ss.addr.Addr()]
		if ss.badCodes >= badCodesPerMinute || (ip != nil && now.Sub(ip.since) <= time.Minute && ip.n >= badCodesPerIPMinute) {
			s.sendErr(ss.addr, errBusy, "Too many wrong codes. Wait a minute, then try again.")
			return
		}
		if c, ok := normalizeCode(string(b[1 : 1+codeLen])); ok {
			r = s.codes[c]
		}
		if r == nil {
			ss.badCodes++
			if ip == nil || now.Sub(ip.since) > time.Minute {
				ip = &badCount{since: now}
				s.badIP[ss.addr.Addr()] = ip
			}
			ip.n++
		}
	default:
		s.sendErr(ss.addr, errBadRequest, "That room could not be joined.")
		return
	}
	s.joinRoom(ss, r)
}

// JOIN_REQUEST: room id u32. The notice is out of band and does not change any seat or race input.
func (s *Server) requestJoin(ss *Session, b []byte, now time.Time) {
	if len(b) != 4 || ss.room != nil {
		return
	}
	r := s.rooms[binary.LittleEndian.Uint32(b)]
	switch {
	case r == nil || !r.public || r.host() == nil:
		s.sendErr(ss.addr, errNoRoom, "That public room has closed.")
	case r.compat != ss.compat:
		s.sendErr(ss.addr, errVersion, "This room uses another version of Riders Rebuilt.")
	case r.count() >= r.seats:
		s.sendErr(ss.addr, errFull, "This room is full.")
	case r.state != roomRacing:
		s.sendErr(ss.addr, errBadRequest, "The room is open now. Press Join to enter.")
	case !r.host().joinNotices:
		s.sendErr(ss.addr, errBadRequest, "This host's version cannot receive join requests.")
	case now.Sub(s.lastJoinRequest[ss.id]) < joinRequestCooldown:
		s.sendErr(ss.addr, errBusy, "You can send a join request once every 90 seconds.")
	default:
		s.lastJoinRequest[ss.id] = now
		notice := newPacket(tJoinNotice).u32(r.id).str(ss.name, nameSize)
		canReturn := r.canReturn()
		for _, member := range r.members {
			if member != nil && member.joinNotices {
				packet := notice.b
				if member.partyReturn && canReturn {
					packet = append(packet, partyReturnFlag)
				}
				s.send(member.addr, packet)
			}
		}
		s.send(ss.addr, newPacket(tJoinRequest).u32(r.id).b)
	}
}

// CHAT_SEND: room id u32, then a single UTF-8 line. The relay supplies the sender's display name.
func (s *Server) roomChat(ss *Session, b []byte, now time.Time) {
	if !ss.roomChat || ss.room == nil || len(b) < 5 || binary.LittleEndian.Uint32(b) != ss.room.id {
		return
	}
	r := ss.room
	chatError := func(message string) {
		s.send(ss.addr, newPacket(tChatError).u32(r.id).raw([]byte(message)).b)
	}
	text := strings.TrimSpace(string(b[4:]))
	if len(b)-4 > maxChatBytes || text == "" || !utf8.ValidString(text) || strings.IndexFunc(text, unicode.IsControl) >= 0 {
		chatError("Enter a single line of up to 160 bytes.")
		return
	}
	if now.Sub(ss.lastChat) < time.Second {
		chatError("Wait a moment before sending another message.")
		return
	}
	ss.lastChat = now
	line := newPacket(tChatLine).u32(r.id).str(ss.name, nameSize).raw([]byte(text)).b
	for _, member := range r.members {
		if member != nil && member.roomChat {
			s.send(member.addr, line)
		}
	}
}

func (s *Server) joinRoom(ss *Session, r *Room) bool {
	switch {
	case r == nil:
		s.sendErr(ss.addr, errNoRoom, "No room has that code. Check it with your friend.")
	case r == ss.room:
		s.roomState(r)
		return true
	case r.compat != ss.compat:
		s.sendErr(ss.addr, errVersion, "This room uses another version of Riders Rebuilt ("+r.build+"). Both players need the same version.")
	case r.state == roomRacing:
		s.sendErr(ss.addr, errRacing, "This room is racing right now. Try again when the race ends.")
	case r.state == roomReturning:
		s.sendErr(ss.addr, errBusy, "The party is returning to its lobby. Try again shortly.")
	case r.count() >= r.seats:
		s.sendErr(ss.addr, errFull, "This room is full.")
	default:
		s.leave(ss, errHostLeft)
		for i := range r.members {
			if r.members[i] == nil {
				r.members[i] = ss
				ss.room, ss.seat, ss.ready, ss.search = r, i, false, time.Time{}
				break
			}
		}
		s.roomState(r)
		return true
	}
	return false
}

// leave takes the session out of its room; when the host leaves, the room closes for everyone.
func (s *Server) leave(ss *Session, why uint16) {
	r := ss.room
	ss.search = time.Time{}
	if r == nil {
		return
	}
	ss.room, ss.ready = nil, false
	ss.returning = false
	r.members[ss.seat] = nil
	// A race goes on without its host (the games hand the host's job to another player among themselves): the room
	// stays, without a host and closed to newcomers, until its last member has left.
	if ss.seat == 0 && r.state == roomRacing && r.count() > 0 {
		s.roomState(r)
		return
	}
	if ss.seat != 0 && r.host() == nil && r.count() == 0 {
		delete(s.rooms, r.id)
		if r.code != "" {
			delete(s.codes, r.code)
		}
		return
	}
	if ss.seat == 0 {
		for i, m := range r.members {
			if m != nil {
				if m.returning {
					s.forget(m)
				}
				m.room, m.ready = nil, false
				m.returning = false
				r.members[i] = nil
				s.sendErr(m.addr, why, "The host closed the room.")
			}
		}
		delete(s.rooms, r.id)
		if r.code != "" {
			delete(s.codes, r.code)
		}
		return
	}
	s.roomState(r)
}

// START: u8 1 = the race begins, 0 = back to the room after a race (host only).
func (s *Server) start(ss *Session, b []byte, now time.Time) {
	r := ss.room
	if r == nil || len(b) != 1 {
		s.refuse("start", b)
		return
	}
	if ss.seat != 0 {
		s.sendErr(ss.addr, errNotHost, "Only the host can start the race.")
		return
	}
	if r.state == roomReturning {
		return
	}
	if b[0] == 1 && r.state == roomOpen {
		if r.count() < 2 {
			s.sendErr(ss.addr, errBadRequest, "Wait for another player to join.")
			return
		}
		r.state = roomRacing
		s.raceDay(now)
		s.raceToday++
	} else if b[0] == 0 {
		r.state = roomOpen
		for _, m := range r.members {
			if m != nil {
				m.ready = false
			}
		}
	}
	s.roomState(r)
}

// PEERS (direct links): a member that announced capability 8 asks for the room key and the public IPv4 address
// and port the server sees for every other member that also announced it, so the games can try to reach each
// other without the detour through this server (the relay keeps forwarding DATA either way). Only members of the
// same room learn each other's address. Answer: key u64, own seat u8, count u8, then per member: seat u8,
// IPv4 (4 bytes, network order), port u16 (little-endian).
func (s *Server) peers(ss *Session, b []byte) {
	r := ss.room
	if r == nil || !ss.directLinks || len(b) != 0 {
		return
	}
	w := newPacket(tPeers).u64(r.directKey).u8(byte(ss.seat))
	at := len(w.b)
	w.u8(0)
	count := 0
	for i, m := range r.members {
		if m == nil || i == ss.seat || !m.directLinks {
			continue
		}
		a := m.addr.Addr().Unmap()
		if !a.Is4() {
			continue
		}
		ip := a.As4()
		w.u8(byte(i)).raw(ip[:]).u16(m.addr.Port())
		count++
	}
	w.b[at] = byte(count)
	s.send(ss.addr, w.b)
}

// RETURN_ROOM is authenticated with the current session token. Each member proves ownership
// of the same token in its next cookie handshake before the relay moves the reserved seat.
func (s *Server) returnRoom(ss *Session, body []byte, now time.Time) {
	r := ss.room
	if len(body) != 4 || r == nil || binary.LittleEndian.Uint32(body) != r.id || r.state != roomRacing {
		return
	}
	if ss.seat != 0 {
		s.sendErr(ss.addr, errNotHost, "Only the host can return the party to the lobby.")
		return
	}
	if !r.canReturn() {
		s.sendErr(ss.addr, errVersion, "Everyone needs a build with party return before you can return together.")
		return
	}
	r.state, r.returnUntil = roomReturning, now.Add(partyReturnTimeout)
	for _, m := range r.members {
		if m != nil {
			m.returning, m.ready = true, false
			m.returnNotice = time.Time{}
			s.notifyReturn(m, now)
		}
	}
}

func (r *Room) canReturn() bool {
	for _, m := range r.members {
		if m != nil && !m.partyReturn {
			return false
		}
	}
	return true
}

func (s *Server) notifyReturn(ss *Session, now time.Time) {
	if now.Sub(ss.returnNotice) < 250*time.Millisecond {
		return
	}
	ss.returnNotice = now
	s.send(ss.addr, newPacket(tReturnRoom).u32(ss.room.id).b)
}

func (s *Server) finishReturn(r *Room, now time.Time) {
	for _, m := range r.members {
		if m != nil && m.returning && now.Before(r.returnUntil) {
			return
		}
	}
	if host := r.host(); host != nil && host.returning {
		s.drop(host)
		return
	}
	for i, m := range r.members {
		if m != nil && m.returning {
			s.forget(m)
			r.members[i] = nil
		}
	}
	r.state, r.returnUntil = roomOpen, time.Time{}
	s.roomState(r)
}

func (s *Server) raceDay(now time.Time) {
	if d := now.UTC().YearDay() + now.UTC().Year()*400; d != s.day {
		s.day, s.raceToday = d, 0
	}
}

// QUICK: u8 1 = search, 0 = stop; rtt ms u16 (to this server). A search first fills an open public room of the same
// version (the lowest host ping, then the fullest); else it pairs two searching players (the one waiting longer hosts).
func (s *Server) quick(ss *Session, b []byte, now time.Time) {
	if len(b) != 3 {
		s.refuse("quick", b)
		return
	}
	ss.rttMs = int(binary.LittleEndian.Uint16(b[1:]))
	if b[0] == 0 {
		ss.search = time.Time{}
		return
	}
	if ss.room != nil {
		s.roomState(ss.room)
		return
	}
	var best *Room
	for _, r := range s.rooms {
		if !r.public || r.state != roomOpen || r.compat != ss.compat || r.count() >= r.seats || r.host() == nil {
			continue
		}
		if best == nil || r.host().rttMs < best.host().rttMs ||
			(r.host().rttMs == best.host().rttMs && r.count() > best.count()) {
			best = r
		}
	}
	if best != nil && s.joinRoom(ss, best) {
		return
	}
	var other *Session
	for _, o := range s.sessions {
		if o != ss && !o.search.IsZero() && o.room == nil && o.compat == ss.compat {
			if other == nil || o.rttMs < other.rttMs {
				other = o
			}
		}
	}
	if other == nil {
		if ss.search.IsZero() {
			ss.search = now
		}
		return
	}
	host, guest := other, ss
	if len(s.rooms) >= s.lim.MaxRooms {
		s.sendErr(ss.addr, errBusy, "The online server is full right now. Try again in a few minutes.")
		return
	}
	r := s.newRoom(host, true, 2, 0, host.name)
	s.joinRoom(guest, r)
}

// DATA: seat mask u8 + payload. Forwarded as FROM: seat u8 + payload, only inside the room.
func (s *Server) data(ss *Session, b []byte) {
	r := ss.room
	if r == nil || len(b) < 2 || len(b)-1 > maxPayload {
		s.refuse("data outside a room or too long", b)
		return
	}
	if r.state == roomReturning {
		return
	}
	mask := b[0]
	out := newPacket(tFrom).u8(byte(ss.seat)).raw(b[1:]).b
	for i, m := range r.members {
		if m != nil && i != ss.seat && mask&(1<<i) != 0 {
			s.send(m.addr, out)
		}
	}
}

// Tick removes silent sessions, ends searches that ran too long, and rotates the cookie key hourly.
func (s *Server) Tick(now time.Time) {
	for _, r := range s.rooms {
		if r.state == roomReturning {
			s.finishReturn(r, now)
		}
	}
	for id, last := range s.lastJoinRequest {
		if now.Sub(last) >= joinRequestCooldown {
			delete(s.lastJoinRequest, id)
		}
	}
	for _, ss := range s.sessions {
		if ss.returning {
			s.notifyReturn(ss, now)
			continue
		}
		if now.Sub(ss.last) > s.lim.SessionTimeout {
			s.drop(ss)
		} else if !ss.search.IsZero() && now.Sub(ss.search) > s.lim.SearchTimeout {
			ss.search = time.Time{}
			s.sendErr(ss.addr, errNoMatch, "Nobody else is searching right now. Try again, or create a room.")
		}
	}
	for a, b := range s.badIP {
		if now.Sub(b.since) > time.Minute {
			delete(s.badIP, a)
		}
	}
	for a, b := range s.pre {
		if now.Sub(b.last) > 10*time.Second {
			delete(s.pre, a)
		}
	}
	if now.Sub(s.keyAt) > time.Hour {
		s.keys[1], s.keys[0], s.keyAt = s.keys[0], randBytes(32), now
	}
	s.raceDay(now)
}
