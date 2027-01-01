package main

// Test builds (docs/notes/test-channel.md): GET /t/<channel>/<name> gives the file <dir>/<channel>/<name>. The channel is 32 hex digits made from
// a key only testers hold, so the address cannot be guessed; there is no listing, and nothing is ever written. What a game does with a file it
// checks itself (latest.sig), so this side only hands out bytes.

import (
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
)

const filesAtOnce = 4 // downloads at the same time; the racers' packets come first

func fileNameOK(s string, hexOnly bool) bool {
	if len(s) == 0 || len(s) > 120 || s[0] == '.' {
		return false
	}
	for _, c := range s {
		switch {
		case c >= '0' && c <= '9', c >= 'a' && c <= 'f':
		case hexOnly:
			return false
		case c >= 'g' && c <= 'z', c >= 'A' && c <= 'Z', c == '.', c == '-', c == '_':
		default:
			return false
		}
	}
	return true
}

func filesHandler(dir string) http.Handler {
	slots := make(chan struct{}, filesAtOnce)
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		part := strings.Split(strings.TrimPrefix(r.URL.Path, "/t/"), "/")
		if (r.Method != http.MethodGet && r.Method != http.MethodHead) || len(part) != 2 || len(part[0]) != 32 ||
			!fileNameOK(part[0], true) || !fileNameOK(part[1], false) {
			http.NotFound(w, r)
			return
		}
		name := filepath.Join(dir, part[0], part[1])
		if st, err := os.Stat(name); err != nil || !st.Mode().IsRegular() {
			http.NotFound(w, r)
			return
		}
		select {
		case slots <- struct{}{}:
			defer func() { <-slots }()
		default:
			w.Header().Set("Retry-After", "60")
			http.Error(w, "busy", http.StatusServiceUnavailable)
			return
		}
		_ = http.NewResponseController(w).SetWriteDeadline(time.Now().Add(30 * time.Minute)) // the status page's 5 s is too short for a zip
		w.Header().Set("Cache-Control", "no-store")
		http.ServeFile(w, r, name)
	})
}
