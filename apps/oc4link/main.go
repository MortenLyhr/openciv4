// oc4link: plays OpenCiv4 with friends over Tailscale, without the Tailscale app.
//
// The game speaks plain TCP to its players and knows nothing of Tailscale. This program, which
// oc4start starts for the game, is a Tailscale machine of its own (tsnet): it needs no
// administrator's rights, and of this computer friends reach the hosted games only, no other port.
// One runs per player and computer, shared by every open copy of the game, so one sign-in serves
// them all.
//
//	oc4link --dir <folder> [--name <machine name>] [--idle 60s] [--control <URL>]
//
// Its answers come as JSON over HTTP on this computer (127.0.0.1), at the port it writes to
// <folder>/oc4link.json with a secret every question must carry: other programs and web pages can
// reach 127.0.0.1 too, and must not open games to friends or connect as the player.
//
//	GET  /status            {"state": "starting|login|running|error", "login": URL, "name", "ip", ...}
//	POST /host?port=2056    the game on that port of this computer, open to friends: {"address"};
//	                        asked again at least once a minute, or it is closed to new ones
//	POST /unhost?port=2056  closed again
//	POST /join?to=NAME[:P]  a friend's game, at an address of this computer: {"address"}
//	POST /logout            the sign-in forgotten
//	POST /quit
//
// It ends by itself once no game has asked it anything for a while and no game is being played.
package main

import (
	"context"
	"crypto/rand"
	"crypto/subtle"
	"encoding/hex"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"tailscale.com/client/local"
	"tailscale.com/envknob"
	"tailscale.com/tsnet"
)

const usualPort = 2056

// A hosted game's port is closed once its game has not asked for it this long: it may have ended
// badly, and another program could take the port.
const hostedFor = time.Minute

type link struct {
	ts     *tsnet.Server
	lc     *local.Client
	secret string
	busy   atomic.Int64 // connections being carried
	asked  atomic.Int64 // when a game last asked anything (Unix seconds)
	quit   chan struct{}
	once   sync.Once

	mu     sync.Mutex
	failed string
	hosted map[int]*hostedGame
}

type hostedGame struct {
	ln     net.Listener
	asked  time.Time
	guests map[string]int // who is linked to it now: a sign-in name, how many links
}

func main() {
	dir := flag.String("dir", "", "the folder for the sign-in (only this user can open it)")
	name := flag.String("name", "", "this machine's name on Tailscale")
	control := flag.String("control", "", "another control server (tests, Headscale)")
	idle := flag.Duration("idle", time.Minute, "end after this long without a game")
	flag.Parse()
	if err := run(*dir, *name, *control, *idle); err != nil {
		fmt.Fprintln(os.Stderr, "oc4link:", err)
		os.Exit(1)
	}
}

func run(dir, name, control string, idle time.Duration) error {
	if dir == "" {
		return errors.New("--dir: where to keep the sign-in")
	}
	if err := os.MkdirAll(dir, 0o700); err != nil {
		return err
	}
	// (one per folder: two machines with one key would throw each other out)
	release, err := lockFolder(filepath.Join(dir, "oc4link.lock"))
	if err != nil {
		return fmt.Errorf("already running for %s", dir)
	}
	defer release()
	if name == "" {
		name = machineName()
	}
	logFile, err := os.OpenFile(filepath.Join(dir, "oc4link.log"), os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o600)
	if err != nil {
		return err
	}
	defer logFile.Close()
	logger := log.New(logFile, "", log.LstdFlags)
	// (tsnet would send its log to Tailscale: the player has not been asked)
	envknob.SetNoLogsNoSupport()

	l := &link{hosted: map[int]*hostedGame{}, quit: make(chan struct{}), secret: newSecret()}
	l.asked.Store(time.Now().Unix())
	// (not a folder named "tailscale": the library would set that one's rights anew on Windows, which a program
	// locked in may not do)
	l.ts = &tsnet.Server{Dir: filepath.Join(dir, "sign-in"), Hostname: name, ControlURL: control, Logf: logger.Printf,
		UserLogf: func(string, ...any) {}} // (the sign-in address is in /status, not in a log)
	defer l.ts.Close()

	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return err
	}
	where := filepath.Join(dir, "oc4link.json")
	if err := writePrivate(where, map[string]any{"port": ln.Addr().(*net.TCPAddr).Port, "secret": l.secret, "pid": os.Getpid()}); err != nil {
		return err
	}
	defer os.Remove(where)
	go l.start()
	server := &http.Server{Handler: l.handler(), ReadHeaderTimeout: 5 * time.Second}
	go server.Serve(ln)
	defer server.Close()
	for {
		select {
		case <-l.quit:
			return nil
		case <-time.After(time.Second):
			l.closeOld()
			if l.busy.Load() == 0 && time.Since(time.Unix(l.asked.Load(), 0)) > idle {
				return nil
			}
		}
	}
}

func (l *link) closeOld() {
	l.mu.Lock()
	defer l.mu.Unlock()
	for port, g := range l.hosted {
		if time.Since(g.asked) > hostedFor {
			g.ln.Close()
			delete(l.hosted, port)
		}
	}
}

func (l *link) start() {
	err := l.ts.Start()
	if err == nil {
		var lc *local.Client
		if lc, err = l.ts.LocalClient(); err == nil {
			l.mu.Lock()
			l.lc = lc
			l.mu.Unlock()
		}
	}
	if err != nil {
		l.mu.Lock()
		l.failed = err.Error()
		l.mu.Unlock()
	}
}

func (l *link) handler() http.Handler {
	mux := http.NewServeMux()
	mux.HandleFunc("GET /status", l.status)
	mux.HandleFunc("POST /host", l.host)
	mux.HandleFunc("POST /unhost", l.unhost)
	mux.HandleFunc("POST /join", l.join)
	mux.HandleFunc("POST /logout", l.logout)
	mux.HandleFunc("POST /quit", func(w http.ResponseWriter, r *http.Request) {
		answer(w, r, map[string]any{})
		l.once.Do(func() { close(l.quit) })
	})
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if subtle.ConstantTimeCompare([]byte(r.Header.Get("X-OC4-Secret")), []byte(l.secret)) != 1 {
			http.Error(w, "no", http.StatusForbidden)
			return
		}
		l.asked.Store(time.Now().Unix())
		mux.ServeHTTP(w, r)
	})
}

type friend struct {
	Name   string `json:"name"`
	Online bool   `json:"online"`
}

func (l *link) status(w http.ResponseWriter, r *http.Request) {
	l.mu.Lock()
	lc, failed := l.lc, l.failed
	guests := map[string][]string{}
	for port, g := range l.hosted {
		names := []string{}
		for n := range g.guests {
			names = append(names, n)
		}
		guests[strconv.Itoa(port)] = names
	}
	l.mu.Unlock()
	out := map[string]any{"state": "starting", "games": guests}
	if failed != "" {
		out["state"], out["error"] = "error", failed
	} else if lc != nil {
		ctx, cancel := context.WithTimeout(r.Context(), 5*time.Second)
		defer cancel()
		st, err := lc.Status(ctx)
		switch {
		case err != nil:
			out["state"], out["error"] = "error", err.Error()
		case st.BackendState == "Running":
			out["state"] = "running"
			if st.Self != nil {
				out["name"] = strings.TrimSuffix(st.Self.DNSName, ".")
			}
			if len(st.TailscaleIPs) > 0 {
				out["ip"] = st.TailscaleIPs[0].String()
			}
			friends := []friend{}
			for _, p := range st.Peer {
				friends = append(friends, friend{strings.TrimSuffix(p.DNSName, "."), p.Online})
			}
			out["friends"] = friends
		case st.BackendState == "NeedsMachineAuth":
			out["state"] = "approval" // (the network's owner has to let the machine in)
		case st.AuthURL != "":
			out["state"], out["login"] = "login", st.AuthURL
		}
	}
	answer(w, r, out)
}

func (l *link) ready(w http.ResponseWriter, r *http.Request) bool {
	l.mu.Lock()
	lc := l.lc
	l.mu.Unlock()
	if lc != nil {
		ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		if st, err := lc.StatusWithoutPeers(ctx); err == nil && st.BackendState == "Running" {
			return true
		}
	}
	problem(w, r, http.StatusConflict, "not signed in to Tailscale")
	return false
}

func portOf(text string) (int, bool) {
	port, err := strconv.Atoi(text)
	return port, err == nil && port >= 1024 && port <= 65535
}

func (l *link) host(w http.ResponseWriter, r *http.Request) {
	port, ok := portOf(r.URL.Query().Get("port"))
	if !ok {
		problem(w, r, http.StatusBadRequest, "no such port")
		return
	}
	if !l.ready(w, r) {
		return
	}
	l.mu.Lock()
	defer l.mu.Unlock()
	if l.hosted[port] == nil {
		ln, err := l.ts.Listen("tcp", fmt.Sprintf(":%d", port))
		if err != nil {
			problem(w, r, http.StatusInternalServerError, err.Error())
			return
		}
		g := &hostedGame{ln: ln, guests: map[string]int{}}
		l.hosted[port] = g
		go l.serve(port, g)
	}
	l.hosted[port].asked = time.Now()
	st, err := l.lc.StatusWithoutPeers(r.Context())
	if err != nil || st.Self == nil {
		problem(w, r, http.StatusInternalServerError, "no name on Tailscale")
		return
	}
	answer(w, r, map[string]any{"address": address(strings.TrimSuffix(st.Self.DNSName, "."), port)})
}

func (l *link) unhost(w http.ResponseWriter, r *http.Request) {
	port, _ := portOf(r.URL.Query().Get("port"))
	l.mu.Lock()
	if g := l.hosted[port]; g != nil {
		g.ln.Close()
		delete(l.hosted, port)
	}
	l.mu.Unlock()
	answer(w, r, map[string]any{})
}

// The friends who come to a hosted game, each carried on to it.
func (l *link) serve(port int, g *hostedGame) {
	for {
		c, err := g.ln.Accept()
		if err != nil {
			return
		}
		go func() {
			defer c.Close()
			who := "?"
			ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
			if id, err := l.lc.WhoIs(ctx, c.RemoteAddr().String()); err == nil && id.UserProfile != nil {
				who = id.UserProfile.LoginName
			}
			cancel()
			game, err := net.DialTimeout("tcp", fmt.Sprintf("127.0.0.1:%d", port), 5*time.Second)
			if err != nil {
				return
			}
			l.count(g, who, 1)
			defer l.count(g, who, -1)
			l.carry(c, game)
		}()
	}
}

func (l *link) count(g *hostedGame, who string, by int) {
	l.mu.Lock()
	defer l.mu.Unlock()
	if g.guests[who] += by; g.guests[who] <= 0 {
		delete(g.guests, who)
	}
}

func (l *link) join(w http.ResponseWriter, r *http.Request) {
	to := r.URL.Query().Get("to")
	name, port := to, usualPort
	if i := strings.LastIndexByte(to, ':'); i >= 0 {
		var ok bool
		if port, ok = portOf(to[i+1:]); !ok {
			problem(w, r, http.StatusBadRequest, "no such port")
			return
		}
		name = to[:i]
	}
	if name == "" {
		problem(w, r, http.StatusBadRequest, "no address")
		return
	}
	if !l.ready(w, r) {
		return
	}
	dial := func(wait time.Duration) (net.Conn, error) {
		ctx, cancel := context.WithTimeout(context.Background(), wait)
		defer cancel()
		return l.ts.Dial(ctx, "tcp", net.JoinHostPort(name, strconv.Itoa(port)))
	}
	// (tried at once, so that a wrong address or a friend not there is said here; the link made
	// is the game's first)
	first, err := dial(20 * time.Second)
	if err != nil {
		problem(w, r, http.StatusBadGateway, "cannot reach "+to)
		return
	}
	ln, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		first.Close()
		problem(w, r, http.StatusInternalServerError, err.Error())
		return
	}
	go func() {
		defer ln.Close()
		for wait := 30 * time.Second; ; wait = 10 * time.Minute { // (the game may come again, after a break)
			ln.(*net.TCPListener).SetDeadline(time.Now().Add(wait))
			c, err := ln.Accept()
			if err != nil {
				if first != nil {
					first.Close()
				}
				return
			}
			far := first
			first = nil
			if far == nil {
				if far, err = dial(20 * time.Second); err != nil {
					c.Close()
					continue
				}
			}
			l.carry(c, far)
		}
	}()
	answer(w, r, map[string]any{"address": ln.Addr().String()})
}

// Both ways until either side ends: then both do, as the game takes a link closed for a player gone.
func (l *link) carry(a, b net.Conn) {
	l.busy.Add(1)
	defer l.busy.Add(-1)
	done := make(chan struct{}, 2)
	one := func(to, from net.Conn) {
		io.Copy(to, from)
		done <- struct{}{}
	}
	go one(a, b)
	go one(b, a)
	<-done
	a.Close()
	b.Close()
	<-done
	l.asked.Store(time.Now().Unix())
}

func (l *link) logout(w http.ResponseWriter, r *http.Request) {
	l.mu.Lock()
	lc := l.lc
	for port, g := range l.hosted {
		g.ln.Close()
		delete(l.hosted, port)
	}
	l.mu.Unlock()
	if lc == nil {
		problem(w, r, http.StatusConflict, "not started")
		return
	}
	if err := lc.Logout(r.Context()); err != nil {
		problem(w, r, http.StatusInternalServerError, err.Error())
		return
	}
	answer(w, r, map[string]any{})
}

func address(name string, port int) string {
	if port == usualPort {
		return name
	}
	return fmt.Sprintf("%s:%d", name, port)
}

// JSON; or, for the game, which then needs no JSON reader, a line for each text ("Accept: text/plain").
func answer(w http.ResponseWriter, r *http.Request, v map[string]any) {
	if r.Header.Get("Accept") == "text/plain" {
		w.Header().Set("Content-Type", "text/plain; charset=utf-8")
		for key, value := range v {
			if text, ok := value.(string); ok {
				fmt.Fprintf(w, "%s %s\n", key, strings.ReplaceAll(text, "\n", " "))
			}
		}
		return
	}
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(v)
}

func problem(w http.ResponseWriter, r *http.Request, code int, why string) {
	if r.Header.Get("Accept") == "text/plain" {
		w.WriteHeader(code)
		fmt.Fprintf(w, "error %s\n", why)
		return
	}
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	json.NewEncoder(w).Encode(map[string]any{"error": why})
}

func newSecret() string {
	b := make([]byte, 24)
	rand.Read(b)
	return hex.EncodeToString(b)
}

// "civ4-" and this computer's name, as a machine name may be.
func machineName() string {
	h, _ := os.Hostname()
	h, _, _ = strings.Cut(strings.ToLower(h), ".")
	h = strings.Trim(regexp.MustCompile(`[^a-z0-9]+`).ReplaceAllString(h, "-"), "-")
	if h == "" {
		h = "player"
	}
	return "civ4-" + h[:min(len(h), 40)]
}

func writePrivate(path string, v any) error {
	b, err := json.Marshal(v)
	if err != nil {
		return err
	}
	os.Remove(path)
	tmp := path + ".new"
	os.Remove(tmp)
	if err := os.WriteFile(tmp, b, 0o600); err != nil {
		return err
	}
	return os.Rename(tmp, path)
}
