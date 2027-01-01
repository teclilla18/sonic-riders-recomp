// riders-relay: the Riders Rebuilt online lobby and relay. One UDP port for players, one HTTP port (local by default)
// for counts. No secrets, no files written; sessions live in memory only.
//
//	riders-relay [-udp :7790] [-status 127.0.0.1:8090] [-files <folder>] [-max-sessions 2000] [-max-rooms 600]
package main

import (
	"encoding/json"
	"errors"
	"flag"
	"log"
	"net"
	"net/http"
	"net/netip"
	"os"
	"os/signal"
	"sync"
	"syscall"
	"time"
)

var version = "dev" // set with -ldflags "-X main.version=..."

type statusDoc struct {
	Up      bool   `json:"up"`
	Version string `json:"version"`
	Counts
	Started string `json:"started"`
	Updated string `json:"updated"`
}

func main() {
	udpAddr := flag.String("udp", ":7790", "UDP address for players")
	statusAddr := flag.String("status", "127.0.0.1:8090", "HTTP address for GET /status (counts only); empty = off")
	lim := DefaultLimits()
	flag.IntVar(&lim.MaxSessions, "max-sessions", lim.MaxSessions, "most players connected at once")
	flag.IntVar(&lim.MaxRooms, "max-rooms", lim.MaxRooms, "most rooms at once")
	flag.IntVar(&lim.SessionsPerIP, "sessions-per-ip", lim.SessionsPerIP, "most players behind one internet address")
	filesDir := flag.String("files", "", "folder of test builds for GET /t/<channel>/<name> on the status address; empty = off")
	debug := flag.Bool("debug", false, "log why each refused packet was refused (type and size only)")
	flag.Parse()

	pc, err := net.ListenPacket("udp", *udpAddr)
	if err != nil {
		log.Fatalf("cannot listen on UDP %s: %v", *udpAddr, err)
	}
	conn := pc.(*net.UDPConn)
	_ = conn.SetReadBuffer(4 << 20)
	_ = conn.SetWriteBuffer(4 << 20)

	srv := NewServer(lim, func(to netip.AddrPort, b []byte) { _, _ = conn.WriteToUDPAddrPort(b, to) })
	if *debug {
		srv.Debug = func(why string, t byte, n int) { log.Printf("refused: %s (type %d, %d bytes)", why, t, n) }
	}
	started := time.Now().UTC()

	var mu sync.Mutex
	doc := statusDoc{Up: true, Version: version, Started: started.Format(time.RFC3339), Updated: started.Format(time.RFC3339)}
	publish := func(now time.Time) {
		mu.Lock()
		doc.Counts, doc.Updated = srv.Counts(), now.UTC().Format(time.RFC3339)
		mu.Unlock()
	}

	if *statusAddr != "" {
		mux := http.NewServeMux()
		mux.HandleFunc("/status", func(w http.ResponseWriter, r *http.Request) {
			mu.Lock()
			body, _ := json.Marshal(doc)
			mu.Unlock()
			w.Header().Set("Content-Type", "application/json")
			w.Header().Set("Access-Control-Allow-Origin", "*")
			w.Header().Set("Cache-Control", "no-store")
			_, _ = w.Write(body)
		})
		mux.HandleFunc("/healthz", func(w http.ResponseWriter, r *http.Request) { _, _ = w.Write([]byte("ok\n")) })
		if *filesDir != "" {
			mux.Handle("/t/", filesHandler(*filesDir))
		}
		hs := &http.Server{Addr: *statusAddr, Handler: mux, ReadTimeout: 5 * time.Second, WriteTimeout: 5 * time.Second}
		go func() {
			if err := hs.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
				log.Printf("status page stopped: %v", err)
			}
		}()
	}

	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	go func() { <-stop; log.Printf("stopping"); _ = conn.Close() }()

	log.Printf("riders-relay %s: players on UDP %s, status on %s", version, conn.LocalAddr(), *statusAddr)
	buf := make([]byte, 2048)
	lastTick, lastLog := time.Now(), time.Now()
	for {
		_ = conn.SetReadDeadline(time.Now().Add(250 * time.Millisecond))
		n, from, err := conn.ReadFromUDPAddrPort(buf)
		now := time.Now()
		if err != nil {
			var ne net.Error
			if !(errors.As(err, &ne) && ne.Timeout()) {
				if errors.Is(err, net.ErrClosed) {
					return
				}
				log.Printf("read: %v", err)
			}
		} else {
			srv.Handle(buf[:n], netip.AddrPortFrom(from.Addr().Unmap(), from.Port()), now)
		}
		if now.Sub(lastTick) >= time.Second {
			srv.Tick(now)
			publish(now)
			lastTick = now
		}
		if now.Sub(lastLog) >= 10*time.Minute { // counts only: no names, ids or addresses in the log
			c := srv.Counts()
			log.Printf("players %d, open public rooms %d, racing %d, races today %d, refused packets %d",
				c.PlayersOnline, c.PublicRooms, c.PlayersRacing, c.RacesToday, srv.dropped)
			lastLog = now
		}
	}
}
