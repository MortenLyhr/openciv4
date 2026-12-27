package main

import (
	"crypto/sha256"
	"encoding/base64"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/http/cookiejar"
	"net/http/httptest"
	"net/url"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

// A stand-in for Steam and Discord: who signs in is who the test says.
type standIn struct {
	*httptest.Server
	steam, discord, name string
	change               func(url.Values) // what somebody who cheats makes of the answer
	valid                bool             // Steam knows the answer as its own
	cancel               bool
	challenge            string
	asked                []string // (who the server says it is, each time it asks Discord)
}

func newStandIn() *standIn {
	o := &standIn{valid: true, steam: "76561190000000001", discord: "100000000000000001", name: "Dora ♥"}
	mux := http.NewServeMux()
	mux.HandleFunc("GET /openid/login", func(w http.ResponseWriter, r *http.Request) {
		id := "https://steamcommunity.com/openid/id/" + o.steam
		q := url.Values{"openid.ns": {"http://specs.openid.net/auth/2.0"}, "openid.mode": {"id_res"}, "openid.op_endpoint": {o.URL + "/openid/login"},
			"openid.claimed_id": {id}, "openid.identity": {id}, "openid.return_to": {r.FormValue("openid.return_to")}, "openid.response_nonce": {"2026-12-25T00:00:00Zx"},
			"openid.assoc_handle": {"1"}, "openid.signed": {"signed,op_endpoint,claimed_id,identity,return_to,response_nonce,assoc_handle"}, "openid.sig": {"x"}}
		if o.change != nil {
			o.change(q)
		}
		http.Redirect(w, r, r.FormValue("openid.return_to")+"&"+q.Encode(), http.StatusFound)
	})
	mux.HandleFunc("POST /openid/login", func(w http.ResponseWriter, r *http.Request) {
		fmt.Fprintf(w, "ns:http://specs.openid.net/auth/2.0\nis_valid:%v\n", o.valid && r.FormValue("openid.mode") == "check_authentication" && r.FormValue("openid.sig") == "x")
	})
	mux.HandleFunc("GET /oauth2/authorize", func(w http.ResponseWriter, r *http.Request) {
		o.challenge = r.FormValue("code_challenge")
		q := url.Values{"state": {r.FormValue("state")}, "code": {"c0de"}}
		if o.cancel {
			q = url.Values{"state": {r.FormValue("state")}, "error": {"access_denied"}}
		}
		http.Redirect(w, r, r.FormValue("redirect_uri")+"?"+q.Encode(), http.StatusFound)
	})
	mux.HandleFunc("POST /api/oauth2/token", func(w http.ResponseWriter, r *http.Request) {
		o.asked = append(o.asked, r.UserAgent())
		sum := sha256.Sum256([]byte(r.FormValue("code_verifier")))
		if r.FormValue("code") != "c0de" || base64.RawURLEncoding.EncodeToString(sum[:]) != o.challenge {
			w.WriteHeader(http.StatusBadRequest)
			io.WriteString(w, `{"error":"invalid_grant"}`)
			return
		}
		io.WriteString(w, `{"access_token":"t0ken","token_type":"Bearer"}`)
	})
	mux.HandleFunc("GET /api/users/@me", func(w http.ResponseWriter, r *http.Request) {
		o.asked = append(o.asked, r.UserAgent())
		if r.Header.Get("Authorization") != "Bearer t0ken" {
			w.WriteHeader(http.StatusUnauthorized)
			return
		}
		json.NewEncoder(w).Encode(map[string]string{"id": o.discord, "username": "dora", "global_name": o.name})
	})
	o.Server = httptest.NewServer(mux)
	return o
}

type browser struct {
	*http.Client
	t  *testing.T
	at string
}

func (b browser) get(path string) (string, string) { // where it ends, and what is there
	b.t.Helper()
	a, err := b.Get(b.at + path)
	if err != nil {
		b.t.Fatal(err)
	}
	defer a.Body.Close()
	text, _ := io.ReadAll(a.Body)
	return strings.TrimPrefix(a.Request.URL.String(), b.at), string(text)
}

func (b browser) post(path, body string) (int, string) {
	b.t.Helper()
	a, err := b.Post(b.at+path, "application/json", strings.NewReader(body))
	if err != nil {
		b.t.Fatal(err)
	}
	defer a.Body.Close()
	text, _ := io.ReadAll(a.Body)
	return a.StatusCode, string(text)
}

func (b browser) signsIn(how, want string) {
	b.t.Helper()
	from := "/api/v1/signin/"
	if strings.Contains(how, "/back") { // (where the service sends them: that address is given to Discord and stays)
		from = "/signin/"
	}
	if at, _ := b.get(from + how); at != want {
		b.t.Fatalf("signing in with %s ends at %s, not %s", how, at, want)
	}
}

func (b browser) says(path, want string) {
	b.t.Helper()
	if _, text := b.get(path); !strings.Contains(text, want) {
		b.t.Fatalf("%s: %s, without %s", path, text, want)
	}
}

var few = []named{{Type: "X", Name: "X"}}
var plain = lists{Maps: []string{"Terra"}, Sizes: few, Speeds: few, Difficulties: few, Civs: []civ{{named: few[0], Leaders: few}}}

func setUp(t *testing.T) (*server, *standIn, func() browser) {
	data := t.TempDir()
	kept, all, err := openData(data)
	if err != nil {
		t.Fatal(err)
	}
	players, err := openAccounts(data, kept, all)
	if err != nil {
		t.Fatal(err)
	}
	o := newStandIn()
	players.options = options{Creates: "all", Made: 2, Running: 1}
	s := newServer(openGames(data, 2, kept, all.Games, players.limits), players, "")
	s.pages = []string{"https://games.example"}
	s.steamAt, s.discordAt = o.URL+"/openid/login", o.URL
	s.tries = newLimiter(1000, time.Second)
	here := httptest.NewServer(s.handler())
	s.address = here.URL
	t.Cleanup(func() { here.Close(); o.Close(); kept.close() })
	return s, o, func() browser {
		jar, _ := cookiejar.New(nil)
		return browser{&http.Client{Jar: jar}, t, here.URL}
	}
}

func (b browser) setsUp(s *server) {
	b.t.Helper()
	if code, text := b.post("/api/v1/setup", `{"Key":"`+s.accounts.currentKey()+`"}`); code != 200 {
		b.t.Fatal(text)
	}
}

func TestSetup(t *testing.T) {
	s, o, open := setUp(t)
	stranger, host := open(), open()
	stranger.signsIn("steam", "/#problem=setup")
	if code, _ := stranger.post("/api/v1/setup", `{"Key":"ABCDEFGHIJKLMNOPQRSTUVWXYZ"}`); code != 403 {
		t.Fatal("a wrong key is taken")
	}
	if code, _ := stranger.post("/api/v1/discord", `{"ID":"123456789012345678"}`); code != 403 {
		t.Fatal("a stranger sets Discord")
	}
	key := s.accounts.currentKey()
	host.setsUp(s)
	if code, text := host.post("/api/v1/discord", `{"ID":"123456789012345678"}`); code != 200 {
		t.Fatal(text)
	}
	host.signsIn("discord", "/")
	host.says("/api/v1/me", `"admin":true`)
	host.says("/api/v1/me", `"name":"Dora"`)
	host.says("/api/v1/admin", `"accounts"`)
	if s.accounts.currentKey() != "" {
		t.Fatal("the setup link still works")
	}
	if code, _ := stranger.post("/api/v1/setup", `{"Key":"`+key+`"}`); code != 403 {
		t.Fatal("the setup link works twice")
	}
	stranger.signsIn("steam", "/")
	stranger.says("/api/v1/me", `"admin":false`)
	stranger.says("/api/v1/admin", "Only an administrator")
	// as after a restart: all as it was
	kept, all, err := openData(s.accounts.data)
	if err != nil {
		t.Fatal(err)
	}
	defer kept.close()
	again, err := openAccounts(s.accounts.data, kept, all)
	if err != nil || !again.ready() || again.discordID() != "123456789012345678" || again.currentKey() != "" {
		t.Fatal("not kept", err)
	}
	s.accounts = again
	host.says("/api/v1/me", `"admin":true`)
	// the same player from another computer; signed out
	other := open()
	other.signsIn("discord", "/")
	other.says("/api/v1/me", `"admin":true`)
	other.post("/api/v1/signout", `{}`)
	if _, text := other.get("/api/v1/me"); strings.Contains(text, `"me"`) {
		t.Fatal("still signed in")
	}
	host.says("/api/v1/me", `"admin":true`)
	// a new link for a lost administrator
	if key, _ := again.setupKey(); key == "" {
		t.Fatal("no new link")
	}
	late := open()
	late.setsUp(s)
	o.steam = "76561190000000009"
	late.signsIn("steam", "/")
	late.says("/api/v1/me", `"admin":true`)
}

func TestFalseAnswers(t *testing.T) {
	s, o, open := setUp(t)
	b := open()
	b.setsUp(s)
	victim := "https://steamcommunity.com/openid/id/76561190000000099"
	for name, change := range map[string]func(url.Values){
		"another's number unsigned":      func(q url.Values) { q.Set("openid.claimed_id", victim) },
		"number not under the signature": func(q url.Values) { q.Set("openid.signed", "signed,op_endpoint,return_to,response_nonce") },
		"twice":                          func(q url.Values) { q.Add("openid.claimed_id", victim) },
		"another site's answer":          func(q url.Values) { q.Set("openid.return_to", "https://elsewhere.example/signin/steam/back") },
		"another service":                func(q url.Values) { q.Set("openid.op_endpoint", "https://elsewhere.example/openid") },
		"a longer address":               func(q url.Values) { x := victim + "/x"; q.Set("openid.claimed_id", x); q.Set("openid.identity", x) },
		"http": func(q url.Values) {
			x := strings.Replace(victim, "https", "http", 1)
			q.Set("openid.claimed_id", x)
			q.Set("openid.identity", x)
		},
	} {
		o.change = change
		if at, _ := b.get("/api/v1/signin/steam"); at != "/#problem=steam" {
			t.Errorf("%s: ends at %s", name, at)
		}
	}
	o.change, o.valid = nil, false
	b.signsIn("steam", "/#problem=steam")
	o.valid, o.change = true, func(q url.Values) { q.Set("openid.mode", "cancel") }
	b.signsIn("steam", "/#problem=cancelled")
	o.change = nil
	// an answer begun in another browser, or not at all
	b.signsIn("steam/back?state=x&openid.mode=id_res", "/#problem=again")
	b.signsIn("steam/back", "/#problem=again")
	b.signsIn("discord/back?code=c0de", "/#problem=again")
	if at, _ := b.get("/api/v1/signin/discord"); at != "/api/v1/signin/discord" { // (not set up: 404)
		t.Error(at)
	}
	b.post("/api/v1/discord", `{"ID":"123456789012345678"}`)
	o.cancel = true
	b.signsIn("discord", "/#problem=cancelled")
	if _, text := b.get("/api/v1/me"); strings.Contains(text, `"me"`) {
		t.Fatal("signed in after all")
	}
}

func TestAddAndBlock(t *testing.T) {
	s, o, open := setUp(t)
	host, anna, bo := open(), open(), open()
	host.setsUp(s)
	host.post("/api/v1/discord", `{"ID":"123456789012345678"}`)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	anna.signsIn("discord?add=1", "/")
	anna.says("/api/v1/me", `"discord":true`)
	o.steam = "76561190000000003"
	bo.signsIn("steam", "/")
	bo.signsIn("discord?add=1", "/#problem=taken")
	bo.says("/api/v1/me", `"discord":false`)
	phone := open()
	phone.signsIn("discord", "/")
	phone.says("/api/v1/me", `"steam":true`)
	id := ""
	for _, u := range s.accounts.all {
		if u.Steam == "76561190000000002" {
			id = u.ID
		}
	}
	if code, _ := bo.post("/api/v1/admin/accounts/"+id, `{"Blocked":true}`); code != 403 {
		t.Fatal("a player blocks another")
	}
	host.post("/api/v1/admin/accounts/"+id, `{"Blocked":true}`)
	if _, text := anna.get("/api/v1/me"); strings.Contains(text, `"me"`) {
		t.Fatal("blocked, and still in")
	}
	phone.signsIn("discord", "/#problem=blocked")
	host.post("/api/v1/admin/accounts/"+id, `{"Blocked":false}`)
	phone.signsIn("discord", "/")
}

func TestGames(t *testing.T) {
	s, o, open := setUp(t)
	host, anna, bo, nobody := open(), open(), open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	o.steam = "76561190000000003"
	bo.signsIn("steam", "/")
	made := `{"Name":"%s","Password":"tundra","Map":"Terra","Size":"X","Speed":"X","Difficulty":"X","Seats":2,"Civs":3,"Timer":-1,"Lists":{"maps":["Terra"],"sizes":[{"type":"X"}],"speeds":[{"type":"X"}],"difficulties":[{"type":"X"}]},"Hidden":%v}`
	if code, _ := nobody.post("/api/v1/games", fmt.Sprintf(made, "a", false)); code != 401 {
		t.Fatal("made without signing in")
	}
	code, text := anna.post("/api/v1/games", fmt.Sprintf(made, "a", false))
	if code != 200 {
		t.Fatal(text)
	}
	g := s.games.all[0]
	at := "/api/v1/games/" + g.ID
	want := func(b browser, path, body string, code int) {
		t.Helper()
		if got, text := b.post(at+path, body); got != code {
			t.Fatalf("%s %s: %d %s, not %d", path, body, got, text, code)
		}
	}
	want(anna, "/sit", `{"Seat":0,"Name":"Anna"}`, 200) // (her own game: no password)
	want(nobody, "/sit", `{"Seat":1,"Name":"Bo","Password":"tundra"}`, 401)
	want(bo, "/sit", `{"Seat":1,"Name":"Bo","Password":"wrong"}`, 403)
	want(bo, "/sit", `{"Seat":0,"Name":"Bo","Password":"tundra"}`, 409)
	want(bo, "/sit", `{"Seat":1,"Name":"Bo","Password":"tundra"}`, 200)
	want(bo, "/stand", `{"Seat":0}`, 403)
	want(bo, "/start", `{}`, 403)
	want(bo, "/end", `{}`, 403)
	anna.says("/api/v1/games", `"name":"Bo"`)
	for _, path := range []string{"/api/v1/games", "/api/v1/games?game=" + g.ID, at + "/leaders", at + "/referee", "/api/v1/saves", "/api/v1/admin", "/api/v1/mods"} {
		if _, text := nobody.get(path); strings.Contains(text, `"games"`) || strings.Contains(text, "Terra") || !strings.Contains(text, "Sign in") && !strings.Contains(text, "key") && !strings.Contains(text, "404") {
			t.Fatal(path, text)
		}
	}
	if _, text := anna.get("/api/v1/games"); strings.Contains(text, s.accounts.all[2].ID) || strings.Contains(text, "7656") {
		t.Fatal("others' numbers are told")
	}
	want(anna, "/stand", `{"Seat":1}`, 200)
	want(bo, "/sit", `{"Seat":1,"Name":"Bo"}`, 200) // (the password was given)
	want(host, "/stand", `{"Seat":1}`, 200)
	want(anna, "/start", `{}`, 200)
	if a, _ := nobody.Get(nobody.at + "/api/v1/play/" + g.ID); a.StatusCode != 401 {
		t.Fatal(a.StatusCode)
	}
	if a, _ := bo.Get(bo.at + "/api/v1/play/" + g.ID); a.StatusCode != 403 {
		t.Fatal(a.StatusCode)
	}
	if code, _ := anna.post("/api/v1/games", fmt.Sprintf(made, "hid", true)); code != 200 {
		t.Fatal(code)
	}
	if code, text := anna.post("/api/v1/games", fmt.Sprintf(made, "c", false)); code != 400 || !strings.Contains(text, "2 games") {
		t.Fatal("no end to games", text)
	}
	if _, text := bo.get("/api/v1/games"); strings.Contains(text, `"hid"`) {
		t.Fatal("a hidden game is in the list")
	}
	bo.says("/api/v1/games?game="+s.games.all[1].ID, `"hid"`)
	host.says("/api/v1/games", `"hid"`)
	want(host, "/end", `{}`, 200)
	// another page cannot use the player's cookies
	r, _ := http.NewRequest("POST", anna.at+"/api/v1/signout", strings.NewReader("{}"))
	r.Header.Set("Origin", "https://elsewhere.example")
	r.Header.Set("Sec-Fetch-Site", "cross-site")
	if a, err := anna.Do(r); err != nil || a.StatusCode != 403 {
		t.Fatal(a.StatusCode, err)
	}
	if left, _ := filepath.Glob(filepath.Join(s.games.data, "*.part")); len(left) != 0 {
		t.Fatal(left)
	}
}

// What Discord is asked for, and Discord alone, from another site's page: somebody new, a no there, Steam added, an account that is another's.
func TestDiscord(t *testing.T) {
	s, o, open := setUp(t)
	const page = "https://games.example"
	s.accounts.options.Creates = "approved"
	host := open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	verifier := strings.Repeat("v", 43)
	sum := sha256.Sum256([]byte(verifier + " " + s.address))
	challenge := base64.RawURLEncoding.EncodeToString(sum[:])
	var asked url.Values
	b := open()
	b.CheckRedirect = func(r *http.Request, _ []*http.Request) error {
		if r.URL.Path == "/oauth2/authorize" {
			asked = r.URL.Query()
		}
		if strings.HasPrefix(r.URL.String(), page) {
			return http.ErrUseLastResponse
		}
		return nil
	}
	comes := func(service, add string) url.Values { // what the page gets
		t.Helper()
		a, err := b.Get(b.at + "/api/v1/signin/" + service + "?" + url.Values{"page": {page}, "challenge": {challenge}}.Encode() + add)
		if err != nil {
			t.Fatal(err)
		}
		a.Body.Close()
		to, _ := url.Parse(a.Header.Get("Location"))
		q, _ := url.ParseQuery(to.Fragment)
		return q
	}
	asks := func(method, path, key, body string) (int, string) {
		t.Helper()
		r, _ := http.NewRequest(method, b.at+path, strings.NewReader(body))
		r.Header.Set("Origin", page)
		if key != "" {
			r.Header.Set("Authorization", "Bearer "+key)
		}
		a, err := b.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		defer a.Body.Close()
		text, _ := io.ReadAll(a.Body)
		return a.StatusCode, string(text)
	}
	key := func(q url.Values, before string) (key string, code int) {
		t.Helper()
		code, text := asks("POST", "/api/v1/key", before, `{"Code":"`+q.Get("code")+`","Verifier":"`+verifier+`"}`)
		json.Unmarshal([]byte(text), &key)
		return key, code
	}
	me := func(key string, want ...string) {
		t.Helper()
		_, text := asks("GET", "/api/v1/me", key, "")
		for _, w := range want {
			if !strings.Contains(text, w) {
				t.Fatal(text, "without", w)
			}
		}
	}
	me("", `"discord":false`)
	host.post("/api/v1/discord", `{"ID":" 123456789012345678 "}`)
	me("", `"discord":true`)
	o.cancel = true
	if q := comes("discord", ""); q.Get("problem") != "cancelled" || q.Has("code") || len(s.accounts.all) != 1 {
		t.Fatal(q)
	}
	o.cancel = false
	mine, _ := key(comes("discord", ""), "")
	for name, want := range map[string]string{"response_type": "code", "client_id": "123456789012345678", "scope": "identify", "redirect_uri": s.address + "/signin/discord/back", "code_challenge_method": "S256"} {
		if asked.Get(name) != want {
			t.Errorf("%s: %q, not %q", name, asked.Get(name), want)
		}
	}
	if len(o.asked) != 2 || o.asked[0] != o.asked[1] || !strings.HasPrefix(o.asked[0], "DiscordBot (https://") {
		t.Error("the server says it is", o.asked)
	}
	me(mine, `"discord":true`, `"steam":false`, `"name":"Dora"`, `"creates":"ask"`)
	asks("POST", "/api/v1/ask", mine, "{}")
	me(mine, `"creates":"asked"`)
	host.post("/api/v1/admin/accounts/"+s.accounts.all[1].ID, `{"Creates":"yes"}`)
	me(mine, `"creates":"yes"`)
	o.steam = "76561190000000002"
	mine, _ = key(comes("steam", "&add=1"), mine)
	me(mine, `"discord":true`, `"steam":true`, `"creates":"yes"`)
	if again, _ := key(comes("steam", ""), ""); len(s.accounts.all) != 2 {
		t.Fatal("another account", again)
	}
	o.steam = "76561190000000003"
	third, _ := key(comes("steam", ""), "")
	if _, code := key(comes("discord", "&add=1"), third); code == 200 || s.accounts.all[2].Discord != "" {
		t.Fatal("another's Discord is taken", code)
	}
}

// The lobby on another site's page.
func TestPage(t *testing.T) {
	s, o, open := setUp(t)
	const page = "https://games.example"
	host := open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	verifier := strings.Repeat("v", 43)
	sum := sha256.Sum256([]byte(verifier + " " + s.address))
	challenge := base64.RawURLEncoding.EncodeToString(sum[:])
	b := open()
	b.CheckRedirect = func(r *http.Request, _ []*http.Request) error {
		if strings.HasPrefix(r.URL.String(), page) {
			return http.ErrUseLastResponse
		}
		return nil
	}
	code := func(b browser) string {
		t.Helper()
		a, err := b.Get(b.at + "/api/v1/signin/steam?" + url.Values{"page": {page}, "challenge": {challenge}}.Encode())
		if err != nil {
			t.Fatal(err)
		}
		to, _ := url.Parse(a.Header.Get("Location"))
		q, _ := url.ParseQuery(to.Fragment)
		if to.Scheme+"://"+to.Host+to.Path != page+"/" || q.Get("code") == "" {
			t.Fatal(a.Status, to)
		}
		return q.Get("code")
	}
	asks := func(b browser, method, path, from, key, body string) (*http.Response, string) {
		t.Helper()
		r, _ := http.NewRequest(method, b.at+path, strings.NewReader(body))
		r.Header.Set("Origin", from)
		r.Header.Set("Sec-Fetch-Site", "cross-site")
		if key != "" {
			r.Header.Set("Authorization", "Bearer "+key)
		}
		a, err := b.Do(r)
		if err != nil {
			t.Fatal(err)
		}
		text, _ := io.ReadAll(a.Body)
		return a, string(text)
	}
	keyFor := func(b browser) string {
		t.Helper()
		a, text := asks(b, "POST", "/api/v1/key", page, "", `{"Code":"`+code(b)+`","Verifier":"`+verifier+`"}`)
		var key string
		if json.Unmarshal([]byte(text), &key); a.StatusCode != 200 || key == "" {
			t.Fatal(text)
		}
		return key
	}
	// a page that is not let in, and a page that did not begin it
	if a, _ := b.Get(b.at + "/api/v1/signin/steam?" + url.Values{"page": {"https://elsewhere.example"}, "challenge": {challenge}}.Encode()); a.StatusCode != 403 {
		t.Fatal(a.Status)
	}
	stolen := code(b)
	if a, _ := asks(b, "POST", "/api/v1/key", page, "", `{"Code":"`+stolen+`","Verifier":"another"}`); a.StatusCode != 403 {
		t.Fatal("a stolen code is good")
	}
	if a, _ := asks(b, "POST", "/api/v1/key", page, "", `{"Code":"`+stolen+`","Verifier":"`+verifier+`"}`); a.StatusCode != 403 {
		t.Fatal("a code has two tries")
	}
	// another server that sent the player here (its page's challenge names that one) cannot use the code
	elsewhere := sha256.Sum256([]byte(verifier + " https://evil.example"))
	own := challenge
	challenge = base64.RawURLEncoding.EncodeToString(elsewhere[:])
	if a, _ := asks(b, "POST", "/api/v1/key", page, "", `{"Code":"`+code(b)+`","Verifier":"`+verifier+`"}`); a.StatusCode != 403 {
		t.Fatal("another server's code is good")
	}
	challenge = own
	// the administrator's own key: signed in, not an administrator there, may make games
	key := keyFor(b)
	a, text := asks(b, "GET", "/api/v1/me", page, key, "")
	if a.Header.Get("Access-Control-Allow-Origin") != page || a.Header.Get("Access-Control-Allow-Credentials") != "" || !strings.Contains(text, `"admin":false`) || !strings.Contains(text, `"creates":"yes"`) {
		t.Fatal(text, a.Header)
	}
	if a, _ := asks(b, "GET", "/api/v1/admin", page, key, ""); a.StatusCode != 403 {
		t.Fatal("a page administers")
	}
	// the server's cookie does not count for a page, nor a page's key as a cookie
	if _, text := asks(host, "GET", "/api/v1/me", page, "", ""); strings.Contains(text, `"me"`) {
		t.Fatal("the cookie counts for a page")
	}
	r, _ := http.NewRequest("GET", b.at+"/api/v1/me", nil)
	r.AddCookie(&http.Cookie{Name: "oc4-session", Value: key})
	if a, err := http.DefaultClient.Do(r); err != nil {
		t.Fatal(err)
	} else if text, _ := io.ReadAll(a.Body); strings.Contains(string(text), `"me"`) {
		t.Fatal("the key counts as a cookie")
	}
	// Discord added to it from the page: only with the account's own key, and the key is another one then
	host.post("/api/v1/discord", `{"ID":"123456789012345678"}`)
	adds := func() string {
		a, err := b.Get(b.at + "/api/v1/signin/discord?" + url.Values{"page": {page}, "challenge": {challenge}, "add": {"1"}}.Encode())
		if err != nil {
			t.Fatal(err)
		}
		to, _ := url.Parse(a.Header.Get("Location"))
		q, _ := url.ParseQuery(to.Fragment)
		return `{"Code":"` + q.Get("code") + `","Verifier":"` + verifier + `"}`
	}
	if a, _ := asks(b, "POST", "/api/v1/key", page, "", adds()); a.StatusCode != 403 || len(s.accounts.all) != 1 || s.accounts.all[0].Discord != "" {
		t.Fatal("added without a key")
	}
	before := key
	if a, text := asks(b, "POST", "/api/v1/key", page, key, adds()); a.StatusCode != 200 || json.Unmarshal([]byte(text), &key) != nil || s.accounts.all[0].Discord == "" {
		t.Fatal(text)
	}
	if _, text := asks(b, "GET", "/api/v1/me", page, key, ""); !strings.Contains(text, `"discord":true`) || !strings.Contains(text, `"runs":true`) {
		t.Fatal(text)
	}
	if _, text := asks(b, "GET", "/api/v1/me", page, before, ""); before == key || strings.Contains(text, `"me"`) {
		t.Fatal("the key before is still good")
	}
	if a, _ := asks(b, "OPTIONS", "/api/v1/games", page, "", ""); a.StatusCode != 204 {
		t.Fatal(a.Status)
	}
	if a, _ := asks(b, "POST", "/api/v1/signout", "https://elsewhere.example", key, "{}"); a.StatusCode != 403 || a.Header.Get("Access-Control-Allow-Origin") != "" {
		t.Fatal("another page is let in")
	}
	asks(b, "POST", "/api/v1/signout", page, key, "{}")
	if _, text := asks(b, "GET", "/api/v1/me", page, key, ""); strings.Contains(text, `"me"`) {
		t.Fatal("still signed in")
	}
	host.says("/api/v1/me", `"admin":true`)
	o.change = func(q url.Values) { q.Set("openid.mode", "cancel") }
	if a, _ := b.Get(b.at + "/api/v1/signin/steam?" + url.Values{"page": {page}, "challenge": {challenge}}.Encode()); !strings.HasPrefix(a.Header.Get("Location"), page+"/#") {
		t.Fatal(a.Header)
	}
	for in, fits := range map[string]bool{"": true, "https://a.example, http://localhost:9": true, "http://a.example": false, "https://*.example": false, "https://a.example/x": false} {
		if _, got := pagesOf(in); got != fits {
			t.Error(in, got)
		}
	}
}

func TestFitName(t *testing.T) {
	for in, want := range map[string]string{"  Dora  ♥ ": "Dora", "<b>x</b>": "bxb", "Æsop O'Neil": "Æsop O'Neil", "": "", "abcdefghijklmnopqrs tuv": "abcdefghijklmnopqrs"} {
		if got := fitName(in); got != want {
			t.Errorf("%q: %q, not %q", in, got, want)
		}
	}
}
