package main

import (
	"context"
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/url"
	"regexp"
	"slices"
	"strings"
	"time"
)

// Signing in with Steam (OpenID 2.0, as partner.steamgames.com/doc/features/auth describes it) and Discord (OAuth 2 with
// PKCE, docs.discord.com/developers/topics/oauth2). The browser goes there and comes back; what it brings back is asked for
// at the service itself before it is believed. Nothing but the player's number there, and Discord's name, is kept.

const nobody = "http://specs.openid.net/auth/2.0/identifier_select" // (Steam finds out who it is)

var (
	steamID     = regexp.MustCompile(`^https://steamcommunity\.com/openid/id/([0-9]{17})$`)
	steamNumber = regexp.MustCompile(`^[0-9]{17}$`)
	discordID   = regexp.MustCompile(`^[0-9]{15,22}$`)
	gameID      = regexp.MustCompile(`^[A-Z0-9]{10}$`)
	outside     = &http.Client{Timeout: 15 * time.Second, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}
)

// What a browser takes along to the service and back, in a cookie of its own.
type journey struct {
	State, Verifier string
	Add             bool   // (one more way into the account signed in)
	Page, Challenge string // (another site's page: pages.go)
}

func (s *server) signIn(w http.ResponseWriter, r *http.Request) {
	if host, _, _ := net.SplitHostPort(r.Host); net.ParseIP(host).IsLoopback() && strings.HasPrefix(s.address, "http://localhost") {
		http.Redirect(w, r, s.address+r.URL.RequestURI(), http.StatusSeeOther) // (the service sends them back to that name)
		return
	}
	if !isService(r.PathValue("service")) {
		http.NotFound(w, r)
		return
	}
	j := journey{State: random(), Verifier: random() + random(), Add: r.URL.Query().Has("add")}
	if q := r.URL.Query(); q.Has("page") {
		if j.Page, j.Challenge = q.Get("page"), q.Get("challenge"); !slices.Contains(s.pages, j.Page) || !challengeWord.MatchString(j.Challenge) {
			http.Error(w, "This server does not let players in from that page. Its own page is "+s.address, http.StatusForbidden)
			return
		}
	}
	service := r.PathValue("service")
	back := s.address + "/signin/" + service + "/back"
	to := ""
	switch id := s.accounts.discordID(); {
	case service == "steam":
		to = s.steamAt + "?" + url.Values{
			"openid.ns": {"http://specs.openid.net/auth/2.0"}, "openid.mode": {"checkid_setup"}, "openid.realm": {s.address},
			"openid.return_to": {back + "?state=" + j.State}, "openid.identity": {nobody}, "openid.claimed_id": {nobody},
		}.Encode()
	case service == "discord" && id != "":
		challenge := sha256.Sum256([]byte(j.Verifier))
		to = s.discordAt + "/oauth2/authorize?" + url.Values{
			"response_type": {"code"}, "client_id": {id}, "scope": {"identify"}, "state": {j.State}, "redirect_uri": {back},
			"code_challenge": {base64.RawURLEncoding.EncodeToString(challenge[:])}, "code_challenge_method": {"S256"},
		}.Encode()
	default:
		http.NotFound(w, r)
		return
	}
	b, _ := json.Marshal(j)
	s.cookie(w, "oc4-journey", base64.RawURLEncoding.EncodeToString(b), 15*time.Minute)
	http.Redirect(w, r, to, http.StatusSeeOther)
}

// (the name goes into the log and into addresses: nothing else is one)
func isService(name string) bool { return name == "steam" || name == "discord" }

func (s *server) signedIn(w http.ResponseWriter, r *http.Request) {
	if !isService(r.PathValue("service")) {
		http.NotFound(w, r)
		return
	}
	var j journey
	if c, err := r.Cookie(s.accounts.cookies + "oc4-journey"); err == nil {
		b, _ := base64.RawURLEncoding.DecodeString(c.Value)
		json.Unmarshal(b, &j)
	}
	s.cookie(w, "oc4-journey", "", -1)
	service := r.PathValue("service")
	if j.Page != "" && !slices.Contains(s.pages, j.Page) {
		http.Error(w, "This server does not let players in from that page.", http.StatusForbidden)
		return
	}
	problem := func(what string, err error) {
		if err != nil {
			log.Printf("signing in with %s: %v", service, err)
		}
		if j.Page != "" {
			http.Redirect(w, r, j.Page+"/#"+url.Values{"server": {s.address}, "problem": {what}}.Encode(), http.StatusSeeOther)
			return
		}
		http.Redirect(w, r, "/#problem="+what, http.StatusSeeOther)
	}
	if j.State == "" || !same(r.URL.Query().Get("state"), j.State) {
		problem("again", nil) // (another tab's, an old one, or not begun here at all)
		return
	}
	var number, name string
	var err error
	switch service {
	case "steam":
		number, err = s.steam(r, j)
	case "discord":
		number, name, err = s.discord(r, j)
	default:
		err = errors.New("no such service")
	}
	if errors.Is(err, errNotNow) {
		problem("cancelled", nil)
		return
	} else if err != nil {
		problem(service, err)
		return
	}
	if j.Page != "" && j.Add {
		add := func(to string) (string, error) { return s.accounts.signIn(service, number, name, to, false, true) }
		http.Redirect(w, r, j.Page+"/#"+url.Values{"server": {s.address}, "code": {s.codes.put(handed{challenge: j.Challenge, add: add})}}.Encode(), http.StatusSeeOther)
		return
	}
	into := ""
	if j.Add {
		me := s.accounts.of(r)
		if me == nil {
			problem("again", nil)
			return
		}
		into = me.ID
	}
	setup := false
	if c, err := r.Cookie(s.accounts.cookies + "oc4-setup"); err == nil && j.Page == "" {
		setup = s.accounts.isSetup(c.Value)
	}
	session, err := s.accounts.signIn(service, number, name, into, setup, j.Page != "")
	switch {
	case errors.Is(err, errSetup) || errors.Is(err, errBlocked) || errors.Is(err, errTaken):
		problem(err.Error(), nil)
		return
	case err != nil:
		problem("again", err)
		return
	}
	if j.Page != "" {
		http.Redirect(w, r, j.Page+"/#"+url.Values{"server": {s.address}, "code": {s.codes.put(handed{key: session, challenge: j.Challenge})}}.Encode(), http.StatusSeeOther)
		return
	}
	if setup {
		s.cookie(w, "oc4-setup", "", -1)
	}
	s.accounts.signOut(r) // (the session this browser had)
	s.cookie(w, "oc4-session", session, signedIn)
	http.Redirect(w, r, "/", http.StatusSeeOther)
}

var errNotNow = errors.New("cancelled")

func (s *server) steam(r *http.Request, j journey) (string, error) {
	q := r.URL.Query()
	if q.Get("openid.mode") == "cancel" {
		return "", errNotNow
	}
	ask := url.Values{}
	for name, values := range q {
		if strings.HasPrefix(name, "openid.") {
			if len(values) != 1 {
				return "", fmt.Errorf("%s is there %d times", name, len(values))
			}
			ask.Set(name, values[0])
		}
	}
	who := steamID.FindStringSubmatch(q.Get("openid.claimed_id"))
	signed := strings.Split(q.Get("openid.signed"), ",")
	switch {
	case q.Get("openid.mode") != "id_res" || q.Get("openid.ns") != "http://specs.openid.net/auth/2.0":
		return "", fmt.Errorf("the answer is %q", q.Get("openid.mode"))
	case who == nil || q.Get("openid.identity") != who[0]:
		return "", errors.New("the answer names nobody")
	case q.Get("openid.return_to") != s.address+"/signin/steam/back?state="+j.State:
		return "", errors.New("the answer is for another page")
	case q.Get("openid.op_endpoint") != s.steamAt:
		return "", errors.New("the answer is another service's")
	}
	for _, needed := range []string{"op_endpoint", "claimed_id", "identity", "return_to", "response_nonce"} {
		if !slices.Contains(signed, needed) {
			return "", fmt.Errorf("%s is not signed", needed)
		}
	}
	ask.Set("openid.mode", "check_authentication")
	b, err := fetch(r.Context(), http.MethodPost, s.steamAt, ask, "")
	if err != nil {
		return "", err
	}
	for line := range strings.Lines(string(b)) {
		if strings.TrimSpace(line) == "is_valid:true" {
			return who[1], nil
		}
	}
	return "", errors.New("Steam does not know this answer")
}

func (s *server) discord(r *http.Request, j journey) (string, string, error) {
	q := r.URL.Query()
	if q.Get("error") == "access_denied" {
		return "", "", errNotNow
	} else if q.Get("code") == "" {
		return "", "", fmt.Errorf("no code: %q", q.Get("error"))
	}
	b, err := fetch(r.Context(), http.MethodPost, s.discordAt+"/api/oauth2/token", url.Values{"grant_type": {"authorization_code"}, "code": {q.Get("code")},
		"client_id": {s.accounts.discordID()}, "redirect_uri": {s.address + "/signin/discord/back"}, "code_verifier": {j.Verifier}}, "")
	if err != nil {
		return "", "", fmt.Errorf("%w (is \"Public Client\" on for the application at Discord?)", err)
	}
	var token struct {
		Token string `json:"access_token"`
	}
	if err := json.Unmarshal(b, &token); err != nil || token.Token == "" {
		return "", "", errors.New("no token in the answer")
	}
	if b, err = fetch(r.Context(), http.MethodGet, s.discordAt+"/api/users/@me", nil, token.Token); err != nil {
		return "", "", err
	}
	var who struct {
		ID       string `json:"id"`
		Username string `json:"username"`
		Name     string `json:"global_name"`
	}
	if err := json.Unmarshal(b, &who); err != nil || !discordID.MatchString(who.ID) {
		return "", "", errors.New("the answer names nobody")
	}
	if who.Name == "" {
		who.Name = who.Username
	}
	return who.ID, who.Name, nil
}

func fetch(ctx context.Context, method, at string, form url.Values, token string) ([]byte, error) {
	r, err := http.NewRequestWithContext(ctx, method, at, strings.NewReader(form.Encode()))
	if err != nil {
		return nil, err
	}
	r.Header.Set("User-Agent", "DiscordBot (https://github.com/bssth/openciv4, 1) oc4server") // (the form docs.discord.com/developers/reference asks for; others may be blocked)
	r.Header.Set("Accept", "application/json, text/plain")
	if form != nil {
		r.Header.Set("Content-Type", "application/x-www-form-urlencoded")
	}
	if token != "" {
		r.Header.Set("Authorization", "Bearer "+token)
	}
	a, err := outside.Do(r)
	if err != nil {
		return nil, err
	}
	defer a.Body.Close()
	b, err := io.ReadAll(io.LimitReader(a.Body, 64<<10))
	if err == nil && a.StatusCode != http.StatusOK {
		var why struct{ Error string }
		json.Unmarshal(b, &why)
		err = fmt.Errorf("%s answers %d %.60q", r.URL.Host, a.StatusCode, why.Error)
	}
	return b, err
}
