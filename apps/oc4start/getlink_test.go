package main

import (
	"archive/zip"
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestGetLink(t *testing.T) {
	s, top := set(t)
	sum := func(b []byte) string { h := sha256.Sum256(b); return hex.EncodeToString(h[:]) }
	program := []byte("the helper")
	pack := func(program []byte) []byte {
		var b bytes.Buffer
		z := zip.NewWriter(&b)
		for name, text := range map[string][]byte{linkName(): program, "oc4link-LICENSES.txt": []byte("licences"), "../other": []byte("no")} {
			w, _ := z.Create(name)
			w.Write(text)
		}
		z.Close()
		return b.Bytes()
	}
	packed := pack(program)
	asked := 0
	server := httptest.NewTLSServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { asked++; w.Write(packed) }))
	defer server.Close()
	oldWeb := web
	web = server.Client()
	t.Cleanup(func() { web = oldWeb; linkURL, linkZip, linkSum = "", "", "" })
	t.Setenv("OC4_LINK", "")
	t.Setenv("OC4_LINK_DIR", filepath.Join(top, "link"))
	if mayHaveLink() {
		t.Fatal("a build that names no helper has one")
	}
	linkURL, linkZip, linkSum = server.URL+"/helper.zip", sum(packed), sum(program)
	state := func() (string, string) {
		for end := time.Now().Add(10 * time.Second); time.Now().Before(end); time.Sleep(5 * time.Millisecond) {
			if state, why := s.getting.state(); state != "download" {
				return state, why
			}
		}
		return "download", "for ever"
	}
	// asked first, with the account and where from; a no downloads nothing
	if answer, _ := s.request("tailscale", nil, nil); answer != "yes" || hasLink() {
		t.Error("whether it can be had:", answer)
	}
	for _, word := range []string{"free Tailscale account", "downloads", "127.0.0.1"} {
		if !strings.Contains(linkQuestion(), word) {
			t.Errorf("the question does not say %q: %s", word, linkQuestion())
		}
	}
	t.Setenv("OC4_START_ANSWER", "no")
	if answer, _ := s.request("tailscale\tstatus", nil, &doorman{}); answer != "no" || asked != 0 {
		t.Error("downloaded after a no:", answer, asked)
	}
	// not the file this starter names
	for _, wrong := range []func(){func() { linkZip = sum([]byte("x")) }, func() { linkZip, linkSum = sum(packed), sum([]byte("x")) }} {
		wrong()
		if got, why := state(); got != "error" || why == "" || hasLink() {
			t.Error("a wrong file:", got, why)
		}
	}
	linkZip, linkSum = sum(packed), sum(program)
	os.MkdirAll(filepath.Join(linkStore(), "0123456789abcdef"), 0o755) // (an older one)
	if got, why := state(); got != "" || linkProgram() != downloadedLink() {
		t.Fatal("not there:", got, why, linkProgram())
	}
	left, _ := os.ReadDir(linkStore())
	if len(left) != 1 {
		t.Error("left behind:", left)
	}
	if _, err := os.Stat(filepath.Join(linkStore(), "other")); err == nil {
		t.Error("more of the zip than its two files")
	}
	if strings.Contains(linkQuestion(), "downloads") || !strings.Contains(linkQuestion(), "free Tailscale account") {
		t.Error("the question once it is here:", linkQuestion())
	}
	// changed since: not started; gone after its download: said, and not again and again
	before := asked
	stillLink(linkProgram())
	if !hasLink() {
		t.Error("the right one was thrown away")
	}
	os.WriteFile(downloadedLink(), []byte("another"), 0o700)
	stillLink(downloadedLink())
	if got, why := state(); got != "error" || !strings.Contains(why, "virus scanner") || asked != before {
		t.Error("gone:", got, why, asked-before)
	}
	s.getting = download{}
	if got, why := state(); got != "" || asked != before+1 {
		t.Error("the next run:", got, why)
	}
}
