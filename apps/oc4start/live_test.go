package main

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// The real helper (LIVE_ZIP, its program's LIVE_SUM): downloaded, checked, started locked in, and asked through
// the door, as the game does it; up to Tailscale's sign-in page. (Not run without them: it asks Tailscale.)
func TestLiveLink(t *testing.T) {
	zipped := os.Getenv("LIVE_ZIP")
	if zipped == "" {
		t.Skip()
	}
	server := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { http.ServeFile(w, r, zipped) }))
	defer server.Close()
	web = server.Client()
	base, _ := os.UserCacheDir()
	base = filepath.Join(base, "openciv4-trial")
	os.RemoveAll(base)
	defer os.RemoveAll(base)
	t.Setenv("OC4_LINK_DIR", filepath.Join(base, "link"))
	t.Setenv("OC4_START_ANSWER", "yes")
	linkURL, linkSum = server.URL+"/h.zip", os.Getenv("LIVE_SUM")
	linkZip, _ = fileSum(zipped)
	s := &starter{asked: map[string]bool{}}
	in, game, _ := os.Pipe()
	gameIn, out, _ := os.Pipe()
	defer game.Close()
	defer gameIn.Close()
	d := &doorman{in: in, out: out}
	defer d.end()
	last := ""
	for end := time.Now().Add(60 * time.Second); time.Now().Before(end); time.Sleep(200 * time.Millisecond) {
		now, _ := s.request("tailscale\tstatus", nil, d)
		if now != last {
			t.Logf("%q (program %s)", now, linkProgram())
			last = now
		}
		if strings.HasPrefix(now, "login") || strings.HasPrefix(now, "error") {
			break
		}
	}
	if !strings.HasPrefix(last, "login") || linkProgram() != downloadedLink() {
		t.Fail()
	}
}
