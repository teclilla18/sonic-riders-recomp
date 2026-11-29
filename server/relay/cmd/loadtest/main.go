// loadtest: simulated races against a riders-relay, to measure what one server can carry. It speaks RRLY v1 like the
// game: each room has 4 (or -seats) players; 60 times a second the host sends one input packet to every guest and each
// guest sends one to the host (lockstep's star), plus 4 pings a second. It reports packets per second, loss and the
// one-way delay through the server. Local use only: point it at a server you run yourself.
//
//	loadtest -server 127.0.0.1:7790 -rooms 50 -seats 4 -seconds 30
package main

import (
	"encoding/binary"
	"flag"
	"fmt"
	"log"
	"net"
	"sort"
	"sync"
	"sync/atomic"
	"time"
)

func hello(id int, cookie []byte) []byte {
	b := make([]byte, 128)
	copy(b, []byte{'R', 'R', 1, 1})
	binary.LittleEndian.PutUint64(b[4:], 11)
	copy(b[12:], "loadtest")
	binary.LittleEndian.PutUint32(b[52:], uint32(id)) // player id
	copy(b[68:], fmt.Sprintf("Bot%d", id))
	b[89] = 1
	copy(b[90:], cookie)
	return b
}

type bot struct {
	conn  *net.UDPConn
	token uint64
	seat  int
	code  string
	room  uint32
}

func (b *bot) send(t byte, body ...byte) {
	p := []byte{'R', 'R', 1, t}
	p = binary.LittleEndian.AppendUint64(p, b.token)
	_, _ = b.conn.Write(append(p, body...))
}

// read waits for one packet of type t (others are skipped).
func (b *bot) read(t byte, d time.Duration) []byte {
	buf := make([]byte, 2048)
	deadline := time.Now().Add(d)
	for time.Now().Before(deadline) {
		_ = b.conn.SetReadDeadline(deadline)
		n, err := b.conn.Read(buf)
		if err != nil {
			return nil
		}
		if n >= 4 && buf[3] == t {
			return append([]byte(nil), buf[:n]...)
		}
	}
	return nil
}

func connect(server *net.UDPAddr, id int) *bot {
	c, err := net.DialUDP("udp", nil, server)
	if err != nil {
		log.Fatal(err)
	}
	_ = c.SetReadBuffer(1 << 20)
	b := &bot{conn: c}
	_, _ = c.Write(hello(id, nil))
	ck := b.read(2, 2*time.Second)
	if ck == nil {
		log.Fatalf("bot %d: no cookie", id)
	}
	_, _ = c.Write(hello(id, ck[4:20]))
	w := b.read(3, 2*time.Second)
	if w == nil {
		log.Fatalf("bot %d: no welcome", id)
	}
	b.token = binary.LittleEndian.Uint64(w[4:])
	return b
}

func main() {
	addr := flag.String("server", "127.0.0.1:7790", "relay to test (your own)")
	rooms := flag.Int("rooms", 20, "rooms racing at once")
	seats := flag.Int("seats", 4, "players per room (2-4)")
	seconds := flag.Int("seconds", 20, "how long to race")
	payload := flag.Int("payload", 46, "bytes per input packet (the game's are ~30-60)")
	flag.Parse()
	server, err := net.ResolveUDPAddr("udp", *addr)
	if err != nil {
		log.Fatal(err)
	}
	var all [][]*bot
	for r := 0; r < *rooms; r++ {
		host := connect(server, r*8)
		create := append([]byte{0, byte(*seats), 0, 0, 0, 0}, make([]byte, 21)...)
		host.send(10, create...)
		room := host.read(11, 2*time.Second)
		if room == nil {
			log.Fatalf("room %d: not created", r)
		}
		code := string(room[8:18])
		group := []*bot{host}
		for s := 1; s < *seats; s++ {
			g := connect(server, r*8+s)
			g.send(14, append(append([]byte{1}, code...), 0)...)
			if g.read(11, 2*time.Second) == nil {
				log.Fatalf("room %d: seat %d could not join", r, s)
			}
			g.seat = s
			group = append(group, g)
		}
		host.send(18, 1)
		all = append(all, group)
	}
	log.Printf("%d rooms of %d players connected; racing for %d s", *rooms, *seats, *seconds)

	var sent, got atomic.Int64
	var mu sync.Mutex
	var delays []time.Duration
	stop := time.Now().Add(time.Duration(*seconds) * time.Second)
	var wg sync.WaitGroup
	for _, group := range all {
		for _, b := range group {
			wg.Add(2)
			go func(b *bot) { // receiver: FROM packets carry the sender's send time
				defer wg.Done()
				buf := make([]byte, 2048)
				var local []time.Duration
				for time.Now().Before(stop.Add(500 * time.Millisecond)) {
					_ = b.conn.SetReadDeadline(time.Now().Add(200 * time.Millisecond))
					n, err := b.conn.Read(buf)
					if err != nil || n < 5+8 || buf[3] != 31 {
						continue
					}
					got.Add(1)
					t := time.Unix(0, int64(binary.LittleEndian.Uint64(buf[5:])))
					if len(local) < 20000 {
						local = append(local, time.Since(t))
					}
				}
				mu.Lock()
				delays = append(delays, local...)
				mu.Unlock()
			}(b)
			go func(b *bot) { // sender: 60 Hz inputs in the star, 4 Hz keepalive
				defer wg.Done()
				tick := time.NewTicker(time.Second / 60)
				defer tick.Stop()
				body := make([]byte, 1+*payload)
				frames := 0
				for now := range tick.C {
					if now.After(stop) {
						return
					}
					binary.LittleEndian.PutUint64(body[1:], uint64(time.Now().UnixNano()))
					if b.seat == 0 {
						for s := 1; s < *seats; s++ {
							body[0] = 1 << s
							b.send(30, body...)
							sent.Add(1)
						}
					} else {
						body[0] = 1
						b.send(30, body...)
						sent.Add(1)
					}
					if frames++; frames%15 == 0 {
						b.send(4, 0, 0)
					}
				}
			}(b)
		}
	}
	wg.Wait()
	sort.Slice(delays, func(i, j int) bool { return delays[i] < delays[j] })
	pct := func(p float64) time.Duration {
		if len(delays) == 0 {
			return 0
		}
		return delays[int(float64(len(delays)-1)*p)]
	}
	s, g := sent.Load(), got.Load()
	loss := 0.0
	if s > 0 {
		loss = 100 * float64(s-g) / float64(s)
	}
	fmt.Printf("rooms %d x %d players, %d s: sent %d, received %d (%.2f %% lost), %.0f packets/s into the server\n",
		*rooms, *seats, *seconds, s, g, loss, float64(s)/float64(*seconds))
	fmt.Printf("one-way delay through the server: median %v, 99th %v, worst %v\n", pct(.5), pct(.99), pct(1))
}
