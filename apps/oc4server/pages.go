package main

import (
	"crypto/sha256"
	"encoding/base64"
	"net/http"
	"net/url"
	"regexp"
	"slices"
	"strings"
	"sync"
	"time"
)

// One page for many servers. A player's browser may have the lobby from another site (--pages names those that are let in), which
// speaks to this server from there. Such a page gets a key of its own for the player who signed in, and nothing it asks counts as
// an administrator's; this server's cookies never count for it. The key is not in any address: the browser comes back from
// signing in with a code, good once and for a short time, and only for the page that began it, for this server (the challenge is made of
// something only that page has, and of this server's address: another server cannot send its players here and use what comes back).

const speaks = 2 // (what the lobby's page and the server say to each other: another number, another page is needed)

// A key, or a referee's, in the place of a WebSocket's protocol: not in the address, which gets written down.
const keyWord = "oc4-key"

var challengeWord = regexp.MustCompile(`^[A-Za-z0-9_-]{43}$`)

type handed struct {
	key, challenge string
	add            func(to string) (string, error) // (instead of a key: another way into the account that asks)
	until          time.Time
}

type codes struct {
	mu  sync.Mutex
	all map[string]handed
}

func (c *codes) put(h handed) string {
	code := random()
	c.mu.Lock()
	defer c.mu.Unlock()
	if c.all == nil {
		c.all = map[string]handed{}
	}
	for old, h := range c.all {
		if time.Now().After(h.until) {
			delete(c.all, old)
		}
	}
	h.until = time.Now().Add(2 * time.Minute)
	c.all[code] = h
	return code
}

func (c *codes) take(code, verifier, address string) (handed, bool) {
	c.mu.Lock()
	h, is := c.all[code]
	delete(c.all, code) // (one try)
	c.mu.Unlock()
	sum := sha256.Sum256([]byte(verifier + " " + address))
	if !is || time.Now().After(h.until) || !same(base64.RawURLEncoding.EncodeToString(sum[:]), h.challenge) {
		return handed{}, false
	}
	return h, true
}

// The pages of --pages, as a browser writes a page's origin.
func pagesOf(list string) ([]string, bool) {
	out := []string{}
	for _, p := range strings.Fields(strings.ReplaceAll(list, ",", " ")) {
		u, err := url.Parse(strings.TrimSuffix(p, "/"))
		if err != nil || u.Host == "" || strings.ContainsAny(u.Host, "*?[\\") || u.Path != "" || u.RawQuery != "" || u.User != nil ||
			u.Scheme != "https" && !(u.Scheme == "http" && u.Hostname() == "localhost") {
			return nil, false
		}
		out = append(out, u.Scheme+"://"+strings.ToLower(u.Host))
	}
	return out, true
}

func (s *server) fromPages(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if from := r.Header.Get("Origin"); from != "" && from != s.address && slices.Contains(s.pages, from) {
			r.Header.Del("Cookie")
			h := w.Header()
			h.Add("Vary", "Origin")
			h.Set("Access-Control-Allow-Origin", from)
			if r.Method == http.MethodOptions {
				h.Set("Access-Control-Allow-Methods", "GET, POST")
				h.Set("Access-Control-Allow-Headers", "authorization, content-type")
				h.Set("Access-Control-Max-Age", "600")
				w.WriteHeader(http.StatusNoContent)
				return
			}
		}
		next.ServeHTTP(w, r)
	})
}

// The key somebody comes with, not by cookie.
func keyOf(r *http.Request) string {
	if key, is := strings.CutPrefix(r.Header.Get("Authorization"), "Bearer "); is {
		return key
	}
	key, _ := strings.CutPrefix(strings.ReplaceAll(r.Header.Get("Sec-WebSocket-Protocol"), " ", ""), keyWord+",")
	if key == keyWord {
		return ""
	}
	return key
}

// Where a session is found among an account's: a page's key is no cookie, and a cookie no page's key.
func (a *accounts) sessionOf(r *http.Request) (hash string, page bool) {
	if key := keyOf(r); key != "" {
		return "page:" + hashOf(key), true
	}
	if c, err := r.Cookie(a.cookies + "oc4-session"); err == nil && c.Value != "" {
		return hashOf(c.Value), false
	}
	return "", false
}
