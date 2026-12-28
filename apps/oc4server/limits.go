package main

import (
	"net"
	"net/http"
	"net/netip"
	"strings"
	"sync"
	"time"
)

// How often something may be done, by who does it (an address, an account): so many at once, and each comes back in time.
type limiter struct {
	most  float64
	every time.Duration // one comes back
	names int           // how many it keeps

	mu   sync.Mutex
	used map[string]*usage
}

type usage struct {
	left float64
	at   time.Time
}

func newLimiter(most int, every time.Duration) *limiter {
	return &limiter{most: float64(most), every: every, names: 10000, used: map[string]*usage{}}
}

func (l *limiter) take(who string) bool {
	l.mu.Lock()
	defer l.mu.Unlock()
	now := time.Now()
	u := l.used[who]
	if u == nil && len(l.used) >= l.names { // (those who have all theirs back are forgotten; if it is still full, the one heard from longest ago:
		for name, u := range l.used { // forgetting all would give everybody, who comes from many addresses too, all of theirs back at once)
			if l.back(u, now) >= l.most {
				delete(l.used, name)
			}
		}
		if len(l.used) >= l.names {
			oldest, at := "", now
			for name, u := range l.used {
				if !u.at.After(at) {
					oldest, at = name, u.at
				}
			}
			delete(l.used, oldest)
		}
	}
	if u == nil {
		u = &usage{left: l.most, at: now}
		l.used[who] = u
	}
	u.left, u.at = l.back(u, now), now
	if u.left < 1 {
		return false
	}
	u.left--
	return true
}

func (l *limiter) back(u *usage, now time.Time) float64 {
	return min(l.most, u.left+float64(now.Sub(u.at))/float64(l.every))
}

// Where somebody comes from. Behind Cloudflare (--behind-cloudflare) every link is its tunnel's, and it says whose it is; without
// that switch nobody is believed who says so. (An IPv6 home has a whole /64 of addresses.)
func (s *server) from(r *http.Request) string {
	host, _, _ := net.SplitHostPort(r.RemoteAddr)
	if s.cloudflare {
		if said := r.Header.Values("CF-Connecting-IP"); len(said) == 1 {
			host = said[0]
		}
	}
	at, err := netip.ParseAddr(host)
	if err != nil {
		return "?"
	}
	if at = at.Unmap().WithZone(""); at.Is6() {
		if home, err := at.Prefix(64); err == nil {
			return home.String()
		}
	}
	return at.String()
}

func (s *server) limited(l *limiter, next http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !l.take(s.from(r)) {
			w.Header().Set("Retry-After", "60")
			fail(w, http.StatusTooManyRequests, "Too many tries. Wait a minute.")
			return
		}
		next(w, r)
	}
}

// No more open links than the server can keep, and, where the address of each is known, no more than so many from one.
type doorkeeper struct {
	net.Listener
	all, each int // (each 0: any number)

	mu    sync.Mutex
	open  int
	where map[string]int
}

func (d *doorkeeper) Accept() (net.Conn, error) {
	for {
		c, err := d.Listener.Accept()
		if err != nil {
			return nil, err
		}
		host, _, _ := net.SplitHostPort(c.RemoteAddr().String())
		d.mu.Lock()
		if d.open >= d.all || d.each > 0 && d.where[host] >= d.each {
			d.mu.Unlock()
			c.Close()
			continue
		}
		d.open++
		d.where[host]++
		d.mu.Unlock()
		return &letIn{Conn: c, leave: sync.OnceFunc(func() {
			d.mu.Lock()
			defer d.mu.Unlock()
			d.open--
			if d.where[host]--; d.where[host] == 0 {
				delete(d.where, host)
			}
		})}, nil
	}
}

type letIn struct {
	net.Conn
	leave func()
}

func (c *letIn) Close() error {
	c.leave()
	return c.Conn.Close()
}

// How much is being done at once, by who does it.
type counter struct {
	mu  sync.Mutex
	now map[string]int
}

func (c *counter) enter(who string, most int) bool {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.now[who] >= most {
		return false
	}
	if c.now == nil {
		c.now = map[string]int{}
	}
	c.now[who]++
	return true
}

func (c *counter) at(who string) int {
	c.mu.Lock()
	defer c.mu.Unlock()
	return c.now[who]
}

func (c *counter) leave(who string) {
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.now[who]--; c.now[who] <= 0 {
		delete(c.now, who)
	}
}

// Nobody has more than some requests open (players' links to their games are counted by account).
func (s *server) fewAtOnce(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if strings.HasPrefix(r.URL.Path, "/api/v1/play/") {
			next.ServeHTTP(w, r)
			return
		}
		who := s.from(r)
		if strings.HasPrefix(r.URL.Path, "/api/v1/") {
			if !s.asking.enter("all", 400) {
				fail(w, http.StatusServiceUnavailable, "The server is busy. Try again in a moment.")
				return
			}
			defer s.asking.leave("all")
		}
		if !s.asking.enter(who, 40) {
			w.Header().Set("Retry-After", "5")
			fail(w, http.StatusTooManyRequests, "Too much at once.")
			return
		}
		defer s.asking.leave(who)
		next.ServeHTTP(w, r)
	})
}

// A file goes out as long as it is taken: who takes nothing for a while is cut off.
type steady struct{ http.ResponseWriter }

func (w *steady) Unwrap() http.ResponseWriter { return w.ResponseWriter }

func (w *steady) Write(b []byte) (int, error) {
	done := 0
	for part := range bytesOf(b, 256<<10) {
		http.NewResponseController(w.ResponseWriter).SetWriteDeadline(time.Now().Add(30 * time.Second))
		n, err := w.ResponseWriter.Write(part)
		if done += n; err != nil {
			return done, err
		}
	}
	return done, nil
}
