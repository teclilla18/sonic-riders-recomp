package main

import (
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"
)

func TestFiles(t *testing.T) {
	dir := t.TempDir()
	id := "0123456789abcdef0123456789abcdef"
	if err := os.MkdirAll(filepath.Join(dir, id, "sub"), 0o755); err != nil {
		t.Fatal(err)
	}
	_ = os.WriteFile(filepath.Join(dir, id, "latest.json"), []byte("{}"), 0o644)
	_ = os.WriteFile(filepath.Join(dir, id, ".hidden"), []byte("x"), 0o644)
	_ = os.WriteFile(filepath.Join(dir, "outside.txt"), []byte("x"), 0o644)
	srv := httptest.NewServer(filesHandler(dir))
	defer srv.Close()
	for path, want := range map[string]int{
		"/t/" + id + "/latest.json":     200,
		"/t/" + id + "/missing.zip":     404,
		"/t/" + id + "/.hidden":         404,
		"/t/" + id + "/sub":             404, // a folder: no listing
		"/t/" + id + "/":                404,
		"/t/" + id:                      404,
		"/t/" + id + "/../outside.txt":  404,
		"/t/" + id + "/%2e%2e/outside.txt": 404,
		"/t/0123/latest.json":           404, // not a channel
		"/t/0123456789ABCDEF0123456789abcdef/latest.json": 404,
	} {
		req, _ := http.NewRequest("GET", srv.URL+path, nil)
		req.URL.Opaque = path // as sent: no cleaning on our side
		res, err := http.DefaultClient.Do(req)
		if err != nil {
			t.Fatal(err)
		}
		body, _ := io.ReadAll(res.Body)
		res.Body.Close()
		if res.StatusCode != want {
			t.Errorf("%s: %d, want %d", path, res.StatusCode, want)
		}
		if want == 200 && string(body) != "{}" {
			t.Errorf("%s: body %q", path, body)
		}
	}
	res, err := http.Post(srv.URL+"/t/"+id+"/latest.json", "text/plain", nil)
	if err != nil {
		t.Fatal(err)
	}
	res.Body.Close()
	if res.StatusCode != 404 {
		t.Errorf("POST: %d, want 404", res.StatusCode)
	}
}
