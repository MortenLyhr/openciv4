package main

import (
	"fmt"
	"net"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestLoginPage(t *testing.T) {
	for page, ok := range map[string]bool{
		"https://login.tailscale.com/a/1b2c3d4e5f":                 true,
		"http://login.tailscale.com/a/1b2c3d4e5f":                  false,
		"https://login.tailscale.com.example.com/a/1":              false,
		"https://login.tailscale.com@example.com/":                 false,
		"https://example.com/https://login.tailscale.com/a/1":      false,
		"https://login.tailscale.com/a/1 --args":                   false,
		"https://login.tailscale.com/a/\"&calc":                    false,
		"file:///Applications/Calculator.app":                      false,
		"":                                                         false,
		"http://127.0.0.1:99/auth/1":                               false,
		"https://login.tailscale.com/" + strings.Repeat("a", 2000): false,
	} {
		if loginPage(page, "") != ok {
			t.Errorf("%q", page)
		}
	}
	if !loginPage("http://127.0.0.1:99/auth/1", "http://127.0.0.1:99") || loginPage("http://127.0.0.1:999/auth/1", "http://127.0.0.1:99") {
		t.Error("another control server's page")
	}
}

// A game that asks for friends on Tailscale when the player says no, and when there is no helper.
func TestTailscaleRefused(t *testing.T) {
	s, top := set(t)
	lines := []string{"tailscale\tstatus", "tailscale\tsignin", "tailscale\thost\t2056", "tailscale\tunhost", "host\t2056\there", "join\tciv4-anna.tail1.ts.net"}
	t.Setenv("OC4_START_ANSWER", "no")
	t.Setenv("OC4_LINK_DIR", filepath.Join(top, "link"))
	t.Setenv("OC4_LINK", filepath.Join(top, "none"))
	if answer, _ := s.request("tailscale", nil, nil); answer != "no" {
		t.Error("a helper that is not there:", answer)
	}
	t.Setenv("OC4_LINK", filepath.Join(top, "home", "secret"))
	if answer, _ := s.request("tailscale", nil, nil); answer != "yes" || s.questions != 0 {
		t.Error("whether it is there:", answer, s.questions)
	}
	for i := 0; i < 10; i++ {
		for _, line := range lines {
			if answer, _ := s.request(line, nil, nil); answer != "no" {
				t.Errorf("%q: %s", line, answer)
			}
		}
	}
	if s.questions > 4 {
		t.Error("questions shown:", s.questions)
	}
	if _, err := os.Stat(filepath.Join(top, "link")); err == nil {
		t.Error("the helper's folder was made")
	}
	t.Setenv("OC4_START_ANSWER", "yes")
	s.asked["tailscale"] = true
	for _, line := range []string{"tailscale\thost\t22", "tailscale\thost\t2056", "tailscale\tsignin", "tailscale\tlogout", "tailscale\thost\t2056\tx", "host\t2056\tthere", "host\t22\there"} {
		if answer, _ := s.request(line, nil, &doorman{}); answer != "no" {
			t.Errorf("%q: %s", line, answer)
		}
	}
}

func TestHelper(t *testing.T) {
	dir := t.TempDir()
	asked := make(chan string, 20)
	game, _ := net.Listen("tcp", "127.0.0.1:0")
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Header.Get("X-OC4-Secret") != "word" {
			w.WriteHeader(403)
			return
		}
		asked <- r.Method + " " + r.URL.String()
		switch r.URL.Path {
		case "/status":
			fmt.Fprint(w, "state running\nname civ4-anna.ts.net\nerror a\tb\x1b\n")
		case "/host":
			fmt.Fprint(w, "address civ4-anna.ts.net\n")
		case "/join":
			if r.URL.Query().Get("to") == "bo.ts.net:2057" {
				fmt.Fprintf(w, "address %s\n", game.Addr())
			} else {
				fmt.Fprint(w, "error cannot reach\n")
			}
		}
	}))
	defer server.Close()
	h := &helper{folder: dir}
	if got := h.order("status"); got != "none" {
		t.Error(got)
	}
	at := func(word string) {
		_, port, _ := net.SplitHostPort(server.Listener.Addr().String())
		os.WriteFile(filepath.Join(dir, "oc4link.json"), []byte(`{"pid":1,"port":`+port+`,"secret":"`+word+`"}`), 0o600)
	}
	at("old")
	if got := h.order("status"); got != "none" {
		t.Error(got)
	}
	at("word")
	for order, want := range map[string]string{"status": "running\t\tciv4-anna.ts.net\ta b ", "host 2056": "yes\tciv4-anna.ts.net", "quit": "no"} {
		if got := h.order(order); got != want {
			t.Errorf("%s: %q", order, got)
		}
	}
	if h.port != 2056 || h.order("unhost") != "yes" || h.port != 0 {
		t.Error("still open:", h.port)
	}
	if c, err := h.reach("bo.ts.net:2057"); err != nil {
		t.Error(err)
	} else {
		c.Close()
	}
	if _, err := h.reach("x&y.ts.net"); err == nil {
		t.Error("reached nobody")
	}
	close(asked)
	var all []string
	for a := range asked {
		all = append(all, a)
	}
	if text := strings.Join(all, ","); !strings.Contains(text, "POST /unhost?port=2056") || !strings.Contains(text, "to=x%26y.ts.net") {
		t.Error(text)
	}
}

// An answer that came too late is not taken for the next order's.
func TestLateAnswer(t *testing.T) {
	in, out, _ := os.Pipe()
	d := &doorman{run: &child{}, orders: out, told: make(chan string, 1)}
	defer in.Close()
	if got := d.order("link", "status", 10*time.Millisecond); got != "no" {
		t.Error(got)
	}
	go func() { d.told <- "1 late"; d.told <- "2 mine" }()
	if got := d.order("link", "status", time.Second); got != "mine" {
		t.Error(got)
	}
}
