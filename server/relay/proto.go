// Riders Rebuilt online relay: wire format (RRLY v1). See docs/notes/online-relay.md.
package main

import (
	"encoding/binary"
	"strings"
)

const (
	protoVersion = 1

	tHello     = 1
	tCookie    = 2
	tWelcome   = 3
	tKeepalive = 4
	tCounts    = 5
	tCreate    = 10
	tRoom      = 11
	tList      = 12
	tRooms     = 13
	tJoin      = 14
	tError     = 15
	tLeave     = 16
	tReady     = 17
	tStart     = 18
	tQuick     = 19
	tData      = 30
	tFrom      = 31

	tJoinRequest = 20
	tJoinNotice  = 21
	tChatSend    = 22
	tChatLine    = 23
	tChatError   = 24
	tReturnRoom  = 25
	tPeers       = 26 // client: empty request; server: the room key and the other capable members' public addresses

	helloSize    = 128 // HELLO is padded to this: the server never answers with more bytes than it got
	headerSize   = 4
	tokenSize    = 8
	nameSize     = 21 // as LAN_NAME in the game
	buildSize    = 40
	cookieSize   = 16
	codeLen      = 10
	maxPayload   = 1024
	maxSeats     = 8 // the game has 8 racers (seats 5-8: runtime/src/seats.c); the DATA seat mask is a u8
	roomsPerPage = 8

	joinNoticeFlag  = 2 // rooms list only: the racing host can display join requests
	roomChatFlag    = 1 // optional byte after the ROOM member list
	partyReturnFlag = 2
	directLinksCap  = 8 // HELLO capability: the game tries direct links to the other racers (PEERS)
	maxChatBytes    = 160
)

// Error codes sent with tError (the text is for the player; the code is for the game's logic).
const (
	errVersion    = 1 // another online version
	errFull       = 2 // the room is full
	errNoRoom     = 3 // no such room or code
	errRacing     = 4 // the race already started
	errHostLeft   = 5 // the host closed the room
	errBusy       = 6 // the server is full
	errBadRequest = 7 // a request the server could not use
	errNotHost    = 8 // only the host can do that
	errNoMatch    = 9 // quick race found nobody (the game may keep searching)
)

// Room codes: 10 random digits, shown as 12345-67890, so consoles and phones type them on the number pad they
// already use for codes. Readers forgive O for 0, I / L for 1, spaces and dashes. Guessing is held off by the
// server's limit on wrong codes (badCodesPerMinute).
const codeDigits = "0123456789"

func normalizeCode(s string) (string, bool) {
	var b strings.Builder
	for _, r := range strings.ToUpper(s) {
		switch {
		case r == '-' || r == ' ' || r == '.':
			continue
		case r == 'O':
			r = '0'
		case r == 'I' || r == 'L':
			r = '1'
		}
		if r < '0' || r > '9' {
			return "", false
		}
		b.WriteRune(r)
	}
	if b.Len() != codeLen {
		return "", false
	}
	return b.String(), true
}

func prettyCode(c string) string {
	if len(c) != codeLen {
		return c
	}
	return c[:5] + "-" + c[5:]
}

// cleanName keeps printable ASCII, trims spaces and limits the length; empty names become "Player".
func cleanName(raw []byte) string {
	var b strings.Builder
	for _, c := range raw {
		if c == 0 {
			break
		}
		if c >= 32 && c < 127 && b.Len() < nameSize-1 {
			b.WriteByte(c)
		}
	}
	n := strings.TrimSpace(b.String())
	if n == "" {
		return "Player"
	}
	return n
}

// fixed copies s into a zero-padded field of n bytes.
func fixed(dst []byte, s string) {
	for i := range dst {
		dst[i] = 0
	}
	copy(dst[:len(dst)-1], s)
}

type writer struct{ b []byte }

func newPacket(t byte) *writer         { return &writer{b: []byte{'R', 'R', protoVersion, t}} }
func (w *writer) u8(v byte) *writer    { w.b = append(w.b, v); return w }
func (w *writer) u16(v uint16) *writer { w.b = binary.LittleEndian.AppendUint16(w.b, v); return w }
func (w *writer) u32(v uint32) *writer { w.b = binary.LittleEndian.AppendUint32(w.b, v); return w }
func (w *writer) u64(v uint64) *writer { w.b = binary.LittleEndian.AppendUint64(w.b, v); return w }
func (w *writer) raw(p []byte) *writer { w.b = append(w.b, p...); return w }
func (w *writer) str(s string, n int) *writer {
	f := make([]byte, n)
	fixed(f, s)
	w.b = append(w.b, f...)
	return w
}
