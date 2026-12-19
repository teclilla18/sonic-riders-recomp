package main

import (
	"encoding/binary"
	"fmt"
	"net/netip"
	"strings"
	"testing"
	"time"
)

type sent struct {
	to netip.AddrPort
	b  []byte
}

type harness struct {
	t   *testing.T
	s   *Server
	out []sent
	now time.Time
}

func newHarness(t *testing.T) *harness {
	h := &harness{t: t, now: time.Date(2026, 11, 28, 12, 0, 0, 0, time.UTC)}
	h.s = NewServer(DefaultLimits(), func(to netip.AddrPort, b []byte) {
		h.out = append(h.out, sent{to, append([]byte(nil), b...)})
	})
	return h
}

func addr(i int) netip.AddrPort {
	return netip.MustParseAddrPort(fmt.Sprintf("198.51.100.%d:40000", i))
}

func (h *harness) take(to netip.AddrPort) []sent {
	var mine, rest []sent
	for _, o := range h.out {
		if o.to == to {
			mine = append(mine, o)
		} else {
			rest = append(rest, o)
		}
	}
	h.out = rest
	return mine
}

func hello(compat uint64, id byte, name string, cookie []byte) []byte {
	w := newPacket(tHello).u64(compat).str("v0.11.0-test", buildSize)
	idb := make([]byte, 16)
	idb[0] = id
	w.raw(idb).str(name, nameSize).u8(1)
	ck := make([]byte, cookieSize)
	copy(ck, cookie)
	w.raw(ck)
	for len(w.b) < helloSize {
		w.b = append(w.b, 0)
	}
	return w.b
}

type client struct {
	h     *harness
	a     netip.AddrPort
	token uint64
}

// connect runs the cookie handshake and returns a client with a session.
func (h *harness) connect(i int, compat uint64, name string) *client {
	a := addr(i)
	h.s.Handle(hello(compat, byte(i), name, nil), a, h.now)
	got := h.take(a)
	if len(got) != 1 || got[0].b[3] != tCookie {
		h.t.Fatalf("expected a cookie, got %v", got)
	}
	if len(got[0].b) > helloSize {
		h.t.Fatalf("cookie reply larger than the hello: %d", len(got[0].b))
	}
	h.s.Handle(hello(compat, byte(i), name, got[0].b[4:4+cookieSize]), a, h.now)
	got = h.take(a)
	if len(got) != 1 || got[0].b[3] != tWelcome {
		h.t.Fatalf("expected welcome, got %v", got)
	}
	return &client{h: h, a: a, token: binary.LittleEndian.Uint64(got[0].b[4:])}
}

func (c *client) send(t byte, body ...byte) {
	w := newPacket(t).u64(c.token).raw(body)
	c.h.s.Handle(w.b, c.a, c.h.now)
}

func (c *client) last(t byte) []byte {
	var r []byte
	for _, o := range c.h.take(c.a) {
		if o.b[3] == t {
			r = o.b
		}
	}
	return r
}

func create(public bool, seats byte) []byte {
	p := byte(0)
	if public {
		p = 1
	}
	b := []byte{p, seats, 0, 0, 0, 0}
	n := make([]byte, nameSize)
	copy(n, "Room")
	return append(b, n...)
}

func roomCode(room []byte) string { return strings.TrimRight(string(room[8:8+codeLen]), "\x00") }

func TestHandshakeNeedsCookieAndNeverAmplifies(t *testing.T) {
	h := newHarness(t)
	a := addr(1)
	h.s.Handle(hello(7, 1, "Sonic", []byte("wrong-cookie-123")), a, h.now)
	got := h.take(a)
	if len(got) != 1 || got[0].b[3] != tCookie || len(h.s.sessions) != 0 {
		t.Fatalf("a wrong cookie must get a cookie and no session: %v %d", got, len(h.s.sessions))
	}
	h.s.Handle(hello(7, 1, "Sonic", nil)[:helloSize-1], a, h.now) // short hello: ignored
	if len(h.take(a)) != 0 {
		t.Fatal("a short hello must get no answer")
	}
	c := h.connect(1, 7, "Sonic")
	if c.token == 0 || len(h.s.sessions) != 1 {
		t.Fatal("no session")
	}
}

func TestPrivateRoomByCodeAndRelay(t *testing.T) {
	h := newHarness(t)
	host, guest, stranger := h.connect(1, 7, "Sonic"), h.connect(2, 7, "Knuckles"), h.connect(3, 7, "Tails")
	host.send(tCreate, create(false, 4)...)
	room := host.last(tRoom)
	code := roomCode(room)
	if len(code) != codeLen {
		t.Fatalf("private room has no code: %q", code)
	}
	// joined by code, typed loosely (lower case, dash, O for 0)
	typed := strings.ToLower(prettyCode(code))
	typed = strings.ReplaceAll(typed, "0", "o")
	guest.send(tJoin, append([]byte{1}, append([]byte(strings.ReplaceAll(typed, "-", "")), 0)...)...)
	if r := guest.last(tRoom); r == nil || r[4+4+codeLen+1] != 1 {
		t.Fatalf("guest not seated: %v", r)
	}
	// a private room is never joined by its id
	id := binary.LittleEndian.Uint32(room[4:])
	stranger.send(tJoin, 0, byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
	if e := stranger.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errNoRoom {
		t.Fatal("private room joined by id")
	}
	h.out = nil
	// relay: host to seat 1 only; the stranger gets nothing
	host.send(tData, 0b10, 'h', 'i')
	if f := guest.last(tFrom); f == nil || f[4] != 0 || string(f[5:]) != "hi" {
		t.Fatalf("guest did not get the data: %v", f)
	}
	if len(h.take(stranger.a)) != 0 {
		t.Fatal("data leaked outside the room")
	}
	// a mask naming an empty seat or the sender sends nothing
	host.send(tData, 0b1101, 'x')
	if len(h.out) != 0 {
		t.Fatalf("data to empty seats: %v", h.out)
	}
	// the other players never see an address: FROM carries only a seat number
	guest.send(tData, 0b1, 'y')
	if f := host.last(tFrom); len(f) != 6 {
		t.Fatalf("unexpected FROM: %v", f)
	}
}

func TestVersionFullAndHostLeaving(t *testing.T) {
	h := newHarness(t)
	host := h.connect(1, 7, "Sonic")
	host.send(tCreate, create(true, 2)...)
	id := binary.LittleEndian.Uint32(host.last(tRoom)[4:])
	join := []byte{0, byte(id), byte(id >> 8), byte(id >> 16), byte(id >> 24)}
	old := h.connect(2, 6, "Old")
	old.send(tJoin, join...)
	if e := old.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errVersion {
		t.Fatal("another version was let in")
	}
	g := h.connect(3, 7, "Guest")
	g.send(tJoin, join...)
	late := h.connect(4, 7, "Late")
	late.send(tJoin, join...)
	if e := late.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errFull {
		t.Fatal("full room let a third in")
	}
	host.send(tLeave)
	if e := g.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errHostLeft {
		t.Fatal("guest not told the host left")
	}
	if len(h.s.rooms) != 0 || g.h.s.sessions[g.token].room != nil {
		t.Fatal("room not cleaned up")
	}
}

func TestStartCountsAndBackToRoom(t *testing.T) {
	h := newHarness(t)
	host, g := h.connect(1, 7, "Sonic"), h.connect(2, 7, "Shadow")
	host.send(tCreate, create(true, 4)...)
	if c := h.s.Counts(); c.PublicRooms != 1 || c.PlayersOnline != 2 {
		t.Fatalf("counts %+v", c)
	}
	id := binary.LittleEndian.Uint32(host.last(tRoom)[4:])
	g.send(tJoin, 0, byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
	g.send(tStart, 1)
	if e := g.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errNotHost {
		t.Fatal("a guest started the race")
	}
	host.send(tStart, 1)
	if c := h.s.Counts(); c.PlayersRacing != 2 || c.RacesToday != 1 || c.PublicRooms != 0 {
		t.Fatalf("counts while racing %+v", c)
	}
	late := h.connect(3, 7, "Late")
	late.send(tJoin, 0, byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
	if e := late.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errRacing {
		t.Fatal("joined a room mid-race")
	}
	host.send(tStart, 0)
	if c := h.s.Counts(); c.PlayersRacing != 0 || c.PublicRooms != 1 {
		t.Fatalf("counts after the race %+v", c)
	}
	h.now = h.now.Add(24 * time.Hour)
	h.s.Tick(h.now)
	if c := h.s.Counts(); c.RacesToday != 0 {
		t.Fatal("races today did not reset")
	}
}

func partyHello(compat uint64, id byte, cookie []byte, resume uint64) []byte {
	p := hello(compat, id, "Player", cookie)
	const capabilities = headerSize + 8 + buildSize + 16 + nameSize + 1 + cookieSize
	p[capabilities] = 7
	binary.LittleEndian.PutUint64(p[capabilities+1:], resume)
	return p
}

func (h *harness) partyHandshake(a netip.AddrPort, id byte, resume uint64) []byte {
	h.t.Helper()
	h.s.Handle(partyHello(7, id, nil, resume), a, h.now)
	got := h.take(a)
	if len(got) != 1 || got[0].b[3] != tCookie {
		h.t.Fatalf("expected a cookie, got %v", got)
	}
	return partyHello(7, id, got[0].b[4:], resume)
}

func (h *harness) partyConnect(a netip.AddrPort, hello []byte) *client {
	h.t.Helper()
	h.s.Handle(hello, a, h.now)
	c := &client{h: h, a: a}
	if welcome := c.last(tWelcome); welcome != nil {
		c.token = binary.LittleEndian.Uint64(welcome[4:])
		return c
	}
	h.t.Fatal("expected a welcome")
	return nil
}

func TestPartyReturnReopensSameRoom(t *testing.T) {
	h := newHarness(t)
	host := h.partyConnect(addr(1), h.partyHandshake(addr(1), 1, 0))
	guest := h.partyConnect(addr(2), h.partyHandshake(addr(2), 2, 0))
	host.send(tCreate, create(true, 4)...)
	id := host.last(tRoom)[4:8]
	join := append([]byte{0}, id...)
	guest.send(tJoin, join...)
	host.send(tStart, 1)
	next := h.connect(3, 7, "New player")
	next.send(tJoinRequest, id...)
	for _, member := range []*client{host, guest} {
		notice := member.last(tJoinNotice)
		if len(notice) != 9+nameSize || notice[8+nameSize] != partyReturnFlag {
			t.Fatal("join request did not advertise the party return")
		}
	}
	guest.send(tReturnRoom, id...)
	if e := guest.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errNotHost {
		t.Fatal("non-host started a party return")
	}
	host.send(tReturnRoom, id...)
	if host.last(tReturnRoom) == nil || guest.last(tReturnRoom) == nil {
		t.Fatal("party was not notified")
	}
	next.send(tJoin, join...)
	if next.last(tError) == nil || h.s.Counts().PublicRooms != 0 {
		t.Fatal("room accepted new players before the party returned")
	}
	// A cookie and a claimed player id are insufficient without the seat's old token.
	wrong := h.partyHandshake(addr(4), 2, host.token)
	h.s.Handle(wrong, addr(4), h.now)
	if e := (&client{h: h, a: addr(4)}).last(tError); e == nil {
		t.Fatal("incorrect seat token was accepted")
	}
	resume := h.partyHandshake(addr(5), 1, host.token)
	newHost := h.partyConnect(addr(5), resume)
	retry := h.partyConnect(addr(5), resume)
	if retry.token != newHost.token || h.s.Counts().PublicRooms != 0 {
		t.Fatal("duplicate handshake replaced the new host or opened the room early")
	}
	newGuest := h.partyConnect(addr(6), h.partyHandshake(addr(6), 2, guest.token))
	r := h.s.rooms[binary.LittleEndian.Uint32(id)]
	if r == nil || r.state != roomOpen || r.host().token != newHost.token || r.members[1].token != newGuest.token {
		t.Fatal("the original room and seats were not restored")
	}
	next.send(tJoin, join...)
	if r.members[2] == nil || r.members[2].token != next.token {
		t.Fatal("the reopened public room did not fill the next seat")
	}
}

func TestPartyReturnReleasesMissingGuest(t *testing.T) {
	h := newHarness(t)
	host := h.partyConnect(addr(1), h.partyHandshake(addr(1), 1, 0))
	guest := h.partyConnect(addr(2), h.partyHandshake(addr(2), 2, 0))
	host.send(tCreate, create(false, 4)...)
	room := host.last(tRoom)
	guest.send(tJoin, append([]byte{1}, append([]byte(roomCode(room)), 0)...)...)
	host.send(tStart, 1)
	host.send(tReturnRoom, room[4:8]...)
	if guest.last(tReturnRoom) == nil {
		t.Fatal("private room guest was not notified")
	}
	newHost := h.partyConnect(addr(5), h.partyHandshake(addr(5), 1, host.token))
	h.now = h.now.Add(partyReturnTimeout)
	newHost.send(tKeepalive)
	h.s.Tick(h.now)
	r := h.s.rooms[binary.LittleEndian.Uint32(room[4:])]
	if r == nil || r.state != roomOpen || r.public || r.code != roomCode(room) || r.members[1] != nil {
		t.Fatal("private room lost its code or kept an expired seat")
	}
}

func TestJoinRequestLeavesRaceRosterIntact(t *testing.T) {
	h := newHarness(t)
	host := h.connect(1, 7, "Host")
	guest := h.connect(2, 7, "Guest")
	late := h.connect(3, 7, "Late")
	other := h.connect(4, 8, "Other version")
	visitor := h.connect(5, 7, "Visitor")
	host.send(tCreate, create(true, 3)...)
	id := host.last(tRoom)[4:8]
	guest.send(tJoin, append([]byte{0}, id...)...)
	host.send(tStart, 1)
	host.last(tRoom)
	guest.last(tRoom)

	late.send(tJoinRequest, id...)
	if late.last(tError) == nil || host.last(tJoinNotice) != nil {
		t.Fatal("sent a notice to a host without notice support")
	}

	h.s.sessions[host.token].joinNotices = true
	h.s.sessions[guest.token].joinNotices = true
	late.send(tList, 0)
	if rooms := late.last(tRooms); len(rooms) < 39 || rooms[35] != roomRacing|joinNoticeFlag {
		t.Fatalf("racing room did not advertise notices: %v", rooms)
	}

	other.send(tJoinRequest, id...)
	if other.last(tError) == nil || host.last(tJoinNotice) != nil {
		t.Fatal("sent a notice from an incompatible client")
	}

	late.send(tJoinRequest, id...)
	if notice := host.last(tJoinNotice); len(notice) != 8+nameSize || string(notice[8:12]) != "Late" {
		t.Fatalf("missing or malformed host notice: %v", notice)
	}
	if ack := late.last(tJoinRequest); len(ack) != 8 || string(ack[4:]) != string(id) {
		t.Fatalf("missing or malformed sender acknowledgement: %v", ack)
	}
	if notice := guest.last(tJoinNotice); len(notice) != 8+nameSize || string(notice[8:12]) != "Late" {
		t.Fatalf("missing or malformed guest notice: %v", notice)
	}
	if h.s.sessions[late.token].room != nil || h.s.Counts().PlayersRacing != 2 || visitor.last(tJoinNotice) != nil {
		t.Fatal("request affected the race roster or notified someone outside the room")
	}

	h.now = h.now.Add(89 * time.Second)
	late = h.connect(3, 7, "Late")
	late.send(tJoinRequest, id...)
	if err := late.last(tError); !strings.Contains(string(err), "once every 90 seconds") || host.last(tJoinNotice) != nil {
		t.Fatal("reconnecting bypassed the player cooldown")
	}
	visitor.send(tJoinRequest, id...)
	if visitor.last(tJoinRequest) == nil || host.last(tJoinNotice) == nil || guest.last(tJoinNotice) == nil {
		t.Fatal("another player should be able to request immediately")
	}
	h.now = h.now.Add(time.Second)
	late.send(tJoinRequest, id...)
	if late.last(tJoinRequest) == nil || host.last(tJoinNotice) == nil || guest.last(tJoinNotice) == nil {
		t.Fatal("join request still blocked at 90 seconds")
	}

	host.send(tStart, 0)
	late.send(tJoin, append([]byte{0}, id...)...)
	if late.last(tRoom) == nil {
		t.Fatal("normal join failed after the room reopened")
	}
}

func TestRoomChatStaysInsideItsRoom(t *testing.T) {
	h := newHarness(t)
	host := h.connect(1, 7, "Host")
	guest := h.connect(2, 7, "Guest")
	visitor := h.connect(3, 7, "Visitor")
	legacy := h.connect(4, 7, "Old client")
	for _, c := range []*client{host, guest, visitor} {
		h.s.sessions[c.token].roomChat = true
	}
	host.send(tCreate, create(true, 4)...)
	room := host.last(tRoom)
	id := room[4:8]
	if room[len(room)-1] != roomChatFlag {
		t.Fatal("new client did not receive chat capability")
	}
	guest.send(tJoin, append([]byte{0}, id...)...)
	legacy.send(tJoin, append([]byte{0}, id...)...)
	host.send(tStart, 1)
	message := append(append([]byte{}, id...), []byte("  Next race?  ")...)
	visitor.send(tChatSend, message...)
	if host.last(tChatLine) != nil {
		t.Fatal("accepted a message from outside the room")
	}
	wrongRoom := append([]byte{}, message...)
	wrongRoom[0] ^= 1
	guest.send(tChatSend, wrongRoom...)
	if host.last(tChatLine) != nil {
		t.Fatal("accepted a message for a stale room")
	}
	guest.send(tChatSend, append(append([]byte{}, id...), 'a', 0, 'b')...)
	if guest.last(tChatError) == nil || host.last(tChatLine) != nil {
		t.Fatal("accepted a line containing a control character")
	}
	guest.send(tChatSend, message...)
	for _, c := range []*client{host, guest} {
		line := c.last(tChatLine)
		if len(line) != 8+nameSize+len("Next race?") || string(line[8:13]) != "Guest" || string(line[8+nameSize:]) != "Next race?" {
			t.Fatalf("missing or incorrect chat delivery: %v", line)
		}
	}
	if visitor.last(tChatLine) != nil || legacy.last(tChatLine) != nil {
		t.Fatal("chat leaked beyond chat-capable members")
	}
	guest.send(tChatSend, message...)
	if guest.last(tChatError) == nil || host.last(tChatLine) != nil {
		t.Fatal("chat cooldown was bypassed")
	}
	h.now = h.now.Add(time.Second)
	guest.send(tChatSend, message...)
	if host.last(tChatLine) == nil {
		t.Fatal("chat still blocked after the cooldown")
	}
}

func TestTokenBoundToAddressAndRateLimit(t *testing.T) {
	h := newHarness(t)
	c := h.connect(1, 7, "Sonic")
	// someone else using the token from another address is ignored
	w := newPacket(tKeepalive).u64(c.token).u16(10)
	h.s.Handle(w.b, addr(9), h.now)
	if len(h.take(addr(9))) != 0 {
		t.Fatal("a stolen token was answered")
	}
	answered := 0
	for i := 0; i < 1000; i++ {
		c.send(tKeepalive, 10, 0)
		answered += len(h.take(c.a))
	}
	limit := int(DefaultLimits().PacketsPerSec)
	if answered > limit+20 || answered < limit-40 {
		t.Fatalf("rate limit let %d of 1000 through in one instant (limit %d)", answered, limit)
	}
}

func TestTimeoutsAndRejoinFromNewAddress(t *testing.T) {
	h := newHarness(t)
	host, g := h.connect(1, 7, "Sonic"), h.connect(2, 7, "Amy")
	host.send(tCreate, create(true, 2)...)
	id := binary.LittleEndian.Uint32(host.last(tRoom)[4:])
	g.send(tJoin, 0, byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
	// the same player (id byte 2) says hello from a new address: the old session goes, a new one comes
	na := addr(52)
	h.s.Handle(hello(7, 2, "Amy", nil), na, h.now)
	ck := h.take(na)[0].b[4 : 4+cookieSize]
	h.s.Handle(hello(7, 2, "Amy", ck), na, h.now)
	if got := h.take(na); len(got) != 1 || got[0].b[3] != tWelcome {
		t.Fatal("the moved player got no session")
	}
	for _, s := range h.s.sessions {
		if s.addr == g.a {
			t.Fatal("old session kept after the player moved")
		}
	}
	h.now = h.now.Add(25 * time.Second)
	h.s.Tick(h.now)
	if len(h.s.sessions) != 0 || len(h.s.rooms) != 0 {
		t.Fatalf("silent sessions or rooms kept: %d %d", len(h.s.sessions), len(h.s.rooms))
	}
}

func TestQuickRacePairsAndFillsRooms(t *testing.T) {
	h := newHarness(t)
	a, b := h.connect(1, 7, "A"), h.connect(2, 7, "B")
	other := h.connect(3, 8, "Other version")
	a.send(tQuick, 1, 40, 0)
	other.send(tQuick, 1, 10, 0)
	if len(h.s.rooms) != 0 {
		t.Fatal("paired different versions")
	}
	b.send(tQuick, 1, 30, 0)
	if len(h.s.rooms) != 1 {
		t.Fatal("two searching players were not paired")
	}
	for _, r := range h.s.rooms {
		if r.host() != h.s.sessions[a.token] || r.count() != 2 {
			t.Fatal("the player who waited longer should host")
		}
		r.seats = 4
	}
	c := h.connect(4, 7, "C")
	c.send(tQuick, 1, 20, 0)
	if h.s.sessions[c.token].room == nil {
		t.Fatal("quick race did not fill an open room")
	}
	h.now = h.now.Add(61 * time.Second)
	other.send(tKeepalive, 0, 0)
	h.s.Tick(h.now)
	if e := other.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errNoMatch {
		t.Fatal("a search that found nobody was not ended")
	}
}

func TestListShowsPublicRoomsOnly(t *testing.T) {
	h := newHarness(t)
	for i := 1; i <= 12; i++ {
		c := h.connect(i, 7, fmt.Sprintf("P%d", i))
		c.send(tCreate, create(i%3 != 0, 4)...)
	}
	viewer := h.connect(50, 7, "Viewer")
	viewer.send(tList, 0)
	r := viewer.last(tRooms)
	if total := binary.LittleEndian.Uint16(r[4:]); total != 8 || r[7] != roomsPerPage {
		t.Fatalf("total %d, page entries %d", total, r[7])
	}
	viewer.send(tList, 1)
	if r = viewer.last(tRooms); r[7] != 0 {
		t.Fatalf("second page should be empty, has %d", r[7])
	}
}

func TestMalformedPacketsAreDropped(t *testing.T) {
	h := newHarness(t)
	c := h.connect(1, 7, "Sonic")
	before := len(h.out)
	for _, p := range [][]byte{{}, {'R'}, {'R', 'R', 9, 1}, {'X', 'R', 1, 1}, {'R', 'R', 1, tData}} {
		h.s.Handle(p, c.a, h.now)
	}
	c.send(tCreate, 1, 9) // bad length and seats
	c.send(tData, 1)      // not in a room
	big := make([]byte, maxPayload+2)
	c.send(tData, big...)
	if e := c.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errBadRequest {
		t.Fatal("bad CREATE not answered with an error")
	}
	if len(h.out) != before {
		t.Fatalf("malformed packets got answers: %v", h.out)
	}
}

func TestCodes(t *testing.T) {
	for in, want := range map[string]string{"12345-67890": "1234567890", "o1il0 98765": "0111098765"} {
		if got, ok := normalizeCode(in); !ok || got != want {
			t.Errorf("%q -> %q %v", in, got, ok)
		}
	}
	for _, bad := range []string{"", "123456789", "12345678901", "12345-6789A"} {
		if _, ok := normalizeCode(bad); ok {
			t.Errorf("%q accepted", bad)
		}
	}
}

func TestWrongCodesAreLimited(t *testing.T) {
	h := newHarness(t)
	host := h.connect(1, 7, "Sonic")
	host.send(tCreate, create(false, 2)...)
	code := roomCode(host.last(tRoom))
	g := h.connect(2, 7, "Guesser")
	wrong := "0000000000"
	if wrong == code {
		wrong = "1111111111"
	}
	for i := 0; i < badCodesPerMinute; i++ {
		g.send(tJoin, append([]byte{1}, append([]byte(wrong), 0)...)...)
		if e := g.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errNoRoom {
			t.Fatalf("try %d: expected no room", i)
		}
	}
	g.send(tJoin, append([]byte{1}, append([]byte(code), 0)...)...)
	if e := g.last(tError); e == nil || binary.LittleEndian.Uint16(e[4:]) != errBusy {
		t.Fatal("the right code after too many wrong ones should wait")
	}
	h.now = h.now.Add(61 * time.Second)
	g.send(tJoin, append([]byte{1}, append([]byte(code), 0)...)...)
	if g.last(tRoom) == nil {
		t.Fatal("after a minute the right code should work")
	}
}

// connectCaps is connect with HELLO capability bits (the byte after the cookie).
func (h *harness) connectCaps(i int, compat uint64, name string, caps byte) *client {
	a := addr(i)
	with := func(ck []byte) []byte {
		b := hello(compat, byte(i), name, ck)
		b[headerSize+8+buildSize+16+nameSize+1+cookieSize] = caps
		return b
	}
	h.s.Handle(with(nil), a, h.now)
	got := h.take(a)
	if len(got) != 1 || got[0].b[3] != tCookie {
		h.t.Fatalf("expected a cookie, got %v", got)
	}
	h.s.Handle(with(got[0].b[4:4+cookieSize]), a, h.now)
	got = h.take(a)
	if len(got) != 1 || got[0].b[3] != tWelcome {
		h.t.Fatalf("expected welcome, got %v", got)
	}
	return &client{h: h, a: a, token: binary.LittleEndian.Uint64(got[0].b[4:])}
}

func TestPeersOnlyInsideTheRoomAndOnlyCapable(t *testing.T) {
	h := newHarness(t)
	host := h.connectCaps(1, 7, "Sonic", directLinksCap)
	guest := h.connectCaps(2, 7, "Knuckles", directLinksCap)
	old := h.connectCaps(3, 7, "Tails", 0)
	stranger := h.connectCaps(4, 7, "Amy", directLinksCap)
	host.send(tCreate, create(false, 4)...)
	code := roomCode(host.last(tRoom))
	for _, c := range []*client{guest, old} {
		c.send(tJoin, append([]byte{1}, append([]byte(code), 0)...)...)
		if c.last(tRoom) == nil {
			t.Fatalf("not seated")
		}
	}
	h.out = nil

	host.send(tPeers)
	p := host.last(tPeers)
	if len(p) != 4+8+2+7 || p[12] != 0 || p[13] != 1 {
		t.Fatalf("host peers: want own seat 0 and one capable member, got %v", p)
	}
	key := binary.LittleEndian.Uint64(p[4:])
	if p[14] != 1 || netip.AddrFrom4([4]byte(p[15:19])) != addr(2).Addr() || binary.LittleEndian.Uint16(p[19:]) != addr(2).Port() {
		t.Fatalf("host peers: guest entry wrong: %v", p[14:])
	}
	guest.send(tPeers)
	g := guest.last(tPeers)
	if len(g) != 4+8+2+7 || g[12] != 1 || g[14] != 0 || binary.LittleEndian.Uint64(g[4:]) != key {
		t.Fatalf("guest peers: want the host and the same key, got %v", g)
	}
	// a member without the capability gets nothing and is never listed; nobody outside the room gets anything
	old.send(tPeers)
	stranger.send(tPeers)
	if old.last(tPeers) != nil || stranger.last(tPeers) != nil {
		t.Fatalf("peers sent to a member without the capability or to a stranger")
	}
	// a request with a body is ignored
	host.send(tPeers, 1)
	if host.last(tPeers) != nil {
		t.Fatalf("peers answered a malformed request")
	}
	// another room has another key
	stranger.send(tCreate, create(false, 2)...)
	stranger.last(tRoom)
	stranger.send(tPeers)
	if o := stranger.last(tPeers); o == nil || binary.LittleEndian.Uint64(o[4:]) == key || o[13] != 0 {
		t.Fatalf("second room: want a different key and no members, got %v", o)
	}
}

// rooms of up to 8 seats (eight-player rooms, runtime/src/seats.c): a public room of 8 fills, data reaches seat 7,
// and a 9th player is refused
func TestEightSeats(t *testing.T) {
	h := newHarness(t)
	host := h.connect(1, 7, "Sonic")
	host.send(tCreate, create(true, 8)...)
	room := host.last(tRoom)
	if room == nil {
		t.Fatal("no room for 8 seats")
	}
	id := binary.LittleEndian.Uint32(room[4:])
	var g []*client
	for i := 0; i < 7; i++ {
		c := h.connect(10+i, 7, fmt.Sprintf("P%d", i+2))
		c.send(tJoin, 0, byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
		if r := c.last(tRoom); r == nil || int(r[4+4+codeLen+1]) != i+1 {
			t.Fatalf("guest %d not seated: %v", i+1, r)
		}
		g = append(g, c)
	}
	late := h.connect(30, 7, "Late")
	late.send(tJoin, 0, byte(id), byte(id>>8), byte(id>>16), byte(id>>24))
	if e := late.last(tError); e == nil {
		t.Fatal("a 9th player joined a room of 8")
	}
	h.out = nil
	host.send(tData, 1<<7, 0xAB)
	if f := g[6].last(tFrom); f == nil || f[4] != 0 || f[5] != 0xAB {
		t.Fatalf("seat 7 did not get the host's data: %v", f)
	}
	other := h.connect(31, 7, "Nine")
	other.send(tCreate, create(true, 9)...)
	if other.last(tRoom) != nil {
		t.Fatal("a room of 9 seats was created")
	}
}
