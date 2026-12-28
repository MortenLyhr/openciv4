package main

import (
	"archive/zip"
	"bytes"
	"encoding/binary"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"testing"
	"time"
)

const aGame = `{"Name":"a","Map":"Terra","Size":"X","Speed":"X","Difficulty":"X","Seats":2,"Civs":3,"Timer":-1,"Lists":{"maps":["Terra"],"sizes":[{"type":"X"}],"speeds":[{"type":"X"}],"difficulties":[{"type":"X"}]}}`

func (b browser) wants(path, body string, code int) string {
	b.t.Helper()
	got, text := b.post(path, body)
	if got != code {
		b.t.Fatalf("%s %s: %d %s, not %d", path, body, got, text, code)
	}
	return text
}

func TestWhoMakesGames(t *testing.T) {
	s, o, open := setUp(t)
	s.accounts.options = usual
	host, anna := open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	anna.wants("/api/v1/name", `{"Name":"<b>"}`, 400)
	anna.wants("/api/v1/name", `{"Name":" Anna  B "}`, 200)
	anna.says("/api/v1/me", `"name":"Anna B"`)
	anna.says("/api/v1/me", `"creates":"ask"`)
	anna.wants("/api/v1/games", aGame, 403)
	anna.wants("/api/v1/ask", `{}`, 200)
	anna.wants("/api/v1/ask", `{}`, 409)
	anna.says("/api/v1/me", `"creates":"asked"`)
	host.says("/api/v1/me", `"asking":1`)
	id := s.accounts.all[1].ID
	anna.wants("/api/v1/admin/accounts/"+id, `{"Creates":"yes"}`, 403)
	anna.wants("/api/v1/admin/options", `{"Creates":"all","Made":3,"Running":1}`, 403)
	host.wants("/api/v1/admin/accounts/"+id, `{"Creates":"yes","MostMade":1}`, 200)
	anna.wants("/api/v1/games", aGame, 200)
	anna.wants("/api/v1/games", aGame, 400)
	host.wants("/api/v1/admin/accounts/"+id, `{"Creates":"no"}`, 200)
	anna.wants("/api/v1/games", aGame, 403)
	anna.wants("/api/v1/ask", `{}`, 409)
	host.wants("/api/v1/admin/options", `{"Creates":"nobody","Made":3,"Running":1}`, 400)
	host.wants("/api/v1/admin/options", `{"Creates":"all","Made":2,"Running":1}`, 200)
	host.wants("/api/v1/admin/accounts/"+id, `{"Creates":""}`, 200)
	anna.wants("/api/v1/games", aGame, 200)
	anna.wants("/api/v1/games", aGame, 400)
	host.wants("/api/v1/admin/options", `{"Creates":"admins","Made":2,"Running":1}`, 200)
	anna.says("/api/v1/me", `"creates":"no"`)
	host.wants("/api/v1/games", aGame, 200)
	// as after a restart
	kept, all, err := openData(s.accounts.data)
	if err != nil || all.Options.Creates != "admins" || len(all.Games) != 3 || len(all.Games[0].Seats) != 2 || all.Accounts[1].Name != "Anna B" {
		t.Fatal(err, all)
	}
	kept.close()
}

func TestTakenOver(t *testing.T) {
	data := t.TempDir()
	os.WriteFile(filepath.Join(data, "accounts.json"), []byte(`{"DiscordID":"123456789012345678","All":[{"ID":"AAAAAAAAAAAAAAAAAAAAAAAAAA","Name":"Dora","Steam":"76561190000000001",
		"Discord":"","DiscordName":"","Admin":true,"Blocked":false,"Since":"2026-12-25T10:00:00Z","Seen":"2026-12-25T10:00:00Z","Sessions":{"abc":"2036-12-25T10:00:00Z"}},
		{"ID":"BBBBBBBBBBBBBBBBBBBBBBBBBB","Name":"Bo","Steam":"","Discord":"100000000000000001","Since":"2026-12-25T10:00:00Z","Seen":"2026-12-25T10:00:00Z"}]}`), 0o600)
	os.WriteFile(filepath.Join(data, "games.json"), []byte(`[{"ID":"ABCDEFGHIJ","Settings":{"Name":"g","Mod":"BULL","Seats":2,"Civs":4,"Timer":-1},"Started":true,
		"Seats":[{"Owner":"BBBBBBBBBBBBBBBBBBBBBBBBBB","Name":"Bo","Civ":"C","Leader":"L"},{}],"Maker":"BBBBBBBBBBBBBBBBBBBBBBBBBB","In":["AAAAAAAAAAAAAAAAAAAAAAAAAA"],"Salt":"YWJj","Hash":"ZGVm","Seed":7}]`), 0o600)
	for range 2 {
		s, all, err := openData(data)
		if err != nil {
			t.Fatal(err)
		}
		s.close()
		g := all.Games[0]
		if all.Discord != "123456789012345678" || len(all.Accounts) != 2 || !all.Accounts[0].Admin || len(all.Accounts[0].Sessions) != 1 || all.Accounts[1].Creates != "yes" ||
			g.Settings.Mod != "BULL" || !g.Started || g.Seats[0].Civ != "C" || len(g.Seats) != 2 || string(g.Hash) != "def" || g.Seed != 7 || len(g.In) != 1 {
			t.Fatalf("%+v %+v", all, g)
		}
	}
	if _, err := os.Stat(filepath.Join(data, "accounts.json.old")); err != nil {
		t.Fatal(err)
	}
}

func TestBackup(t *testing.T) {
	s, o, open := setUp(t)
	host, anna := open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	anna.wants("/api/v1/games", aGame, 200)
	g := s.games.all[0]
	save := filepath.Join(s.games.folder(g), "game.CivBeyondSwordSave")
	os.MkdirAll(filepath.Dir(save), 0o700)
	os.WriteFile(save, []byte("a save"), 0o600)
	anna.wants("/api/v1/admin/backups", `{}`, 403)
	name := strings.Trim(strings.TrimSpace(host.wants("/api/v1/admin/backups", `{}`, 200)), `"`)
	if _, text := anna.get("/api/v1/admin/backups/" + name); !strings.Contains(text, "Only an administrator") {
		t.Fatal(text)
	}
	_, packed := host.get("/api/v1/admin/backups/" + name)
	if _, text := host.get("/api/v1/admin/backups/..%2Fserver.db"); strings.Contains(text, "SQLite") {
		t.Fatal("any file is given")
	}

	// into a new server, by somebody the copy does not know as an administrator
	n, o2, open2 := setUp(t)
	o2.steam = "76561190000000002"
	eve := open2()
	eve.setsUp(n)
	eve.signsIn("steam", "/")
	eve.wants("/api/v1/games", aGame, 200)
	eve.wants("/api/v1/admin/restore", packed, 200)
	eve.says("/api/v1/me", `"admin":true`)
	if len(n.accounts.all) != 2 || len(n.games.all) != 1 || n.games.all[0].ID != g.ID || n.games.all[0].Seats == nil {
		t.Fatal(n.games.all)
	}
	if b, _ := os.ReadFile(filepath.Join(n.games.folder(g), "game.CivBeyondSwordSave")); string(b) != "a save" {
		t.Fatal("the save is not back")
	}
	if len(n.backups.list()) != 1 { // (what was there before)
		t.Fatal(n.backups.list())
	}

	// and files that are no copy
	bad := func(why string, files ...string) {
		t.Helper()
		var b bytes.Buffer
		z := zip.NewWriter(&b)
		for i := 0; i < len(files); i += 2 {
			w, _ := z.Create(files[i])
			io.WriteString(w, files[i+1])
		}
		z.Close()
		if text := eve.wants("/api/v1/admin/restore", b.String(), 400); !strings.Contains(text, why) {
			t.Fatal(text)
		}
	}
	eve.wants("/api/v1/admin/restore", "rubbish", 400)
	bad("not a copy", "games/ABCDEFGHIJ/game.CivBeyondSwordSave", "x")
	bad("is in it", "../../x", "x")
	bad("is in it", "games/ABCDEFGHIJ/../../../x.CivBeyondSwordSave", "x")
	bad("cannot be read", "server.db", "no database at all, but long enough to look at it")
	z, _ := zip.NewReader(strings.NewReader(packed), int64(len(packed)))
	f, _ := z.Open("server.db")
	db, _ := io.ReadAll(f)
	at := filepath.Join(t.TempDir(), "x.db")
	os.WriteFile(at, db, 0o600)
	st, err := openStore(at)
	if err != nil {
		t.Fatal(err)
	}
	st.db.Exec("PRAGMA foreign_keys=0; UPDATE games SET id='../../../x'; UPDATE seats SET game='../../../x'")
	st.close()
	db, _ = os.ReadFile(at)
	bad("does not fit", "server.db", string(db))
	if len(n.games.all) != 1 || n.games.all[0].ID != g.ID {
		t.Fatal("changed by a bad copy")
	}
}

func TestBackupsKept(t *testing.T) {
	s, _, _ := setUp(t)
	os.MkdirAll(s.backups.folder(), 0o700)
	for i := range 9 {
		os.WriteFile(filepath.Join(s.backups.folder(), "openciv4-server-2020-01-0"+strconv.Itoa(i+1)+"-000000.zip"), nil, 0o600)
	}
	os.WriteFile(filepath.Join(s.backups.folder(), "mine.zip"), nil, 0o600)
	name, err := s.backups.make()
	if all := s.backups.list(); err != nil || len(all) != backupsKept || all[0] != name {
		t.Fatal(err, all)
	}
	if left, _ := os.ReadDir(s.backups.folder()); len(left) != backupsKept+1 {
		t.Fatal(left)
	}
}

func TestLimits(t *testing.T) {
	l := newLimiter(2, 20*time.Millisecond)
	if !l.take("a") || !l.take("a") || l.take("a") || !l.take("b") {
		t.Fatal("wrong count")
	}
	time.Sleep(25 * time.Millisecond)
	if !l.take("a") || l.take("a") {
		t.Fatal("nothing comes back, or too much")
	}
	// full of names in use: a new one pushes out the one heard from longest ago, and nobody else gets theirs back
	l = newLimiter(1, time.Hour)
	l.names = 3
	for _, who := range []string{"x", "y", "z", "w"} {
		if !l.take(who) {
			t.Fatal(who)
		}
		time.Sleep(time.Millisecond)
	}
	if l.used["x"] != nil || len(l.used) != 3 || l.take("y") || l.take("z") || l.take("w") {
		t.Fatal("the full limiter forgot the wrong ones", len(l.used))
	}
	s := &server{}
	r := httptest.NewRequest("GET", "/", nil)
	r.RemoteAddr = "[2001:db8:1:2:3::4]:5"
	r.Header.Set("CF-Connecting-IP", "203.0.113.9")
	if at := s.from(r); at != "2001:db8:1:2::/64" {
		t.Fatal(at)
	}
	s.cloudflare = true
	if at := s.from(r); at != "203.0.113.9" {
		t.Fatal(at)
	}

	n, _, open := setUp(t)
	n.tries.most, n.tries.every = 3, time.Hour
	b := open()
	for range 3 {
		b.wants("/api/v1/setup", `{"Key":"x"}`, 403)
	}
	b.wants("/api/v1/setup", `{"Key":"x"}`, 429)
}

// (as the review of 2026-12-26 found them)
func TestGameTakenOver(t *testing.T) {
	s, _, _ := setUp(t)
	s.games.all = []*game{{ID: "ABCDEFGHIJ", Seats: []seat{{}}}, {ID: "BBCDEFGHIJ", Seats: []seat{{}}}, {ID: "CBCDEFGHIJ", Seats: []seat{{}}}}
	at := func(i int) string { return s.games.saved(s.games.all[i]) }
	os.MkdirAll(at(0), 0o700)
	os.MkdirAll(filepath.Dir(at(1)), 0o700)
	os.MkdirAll(filepath.Dir(at(2)), 0o700)
	os.WriteFile(at(1), nil, 0o600)
	os.Truncate(at(1), 1<<40)
	os.WriteFile(at(2), []byte("good"), 0o600)
	os.WriteFile(at(2)+".x", []byte("bad"), 0o600)
	name, err := s.backups.make()
	if err != nil {
		t.Fatal(err)
	}
	z, _ := zip.OpenReader(filepath.Join(s.backups.folder(), name))
	defer z.Close()
	if len(z.File) != 2 || z.File[1].Name != "games/CBCDEFGHIJ/game.CivBeyondSwordSave" {
		t.Fatal(z.File)
	}
}

func TestSignedInTooOften(t *testing.T) {
	s, _, _ := setUp(t)
	var last string
	for i := range 30 {
		var err error
		if last, err = s.accounts.signIn("steam", "76561190000000001", "", "", i == 0, false); err != nil {
			t.Fatal(err)
		}
	}
	u := s.accounts.all[0]
	if len(u.Sessions) != 20 {
		t.Fatal(len(u.Sessions))
	}
	r := httptest.NewRequest("GET", "/", nil)
	r.AddCookie(&http.Cookie{Name: "oc4-session", Value: last})
	if s.accounts.of(r) == nil {
		t.Fatal("the newest is gone")
	}
	if s.accounts.blocked(u.ID) || !s.accounts.blocked("nobody") {
		t.Fatal("wrong about who is blocked")
	}
	u.Blocked = true
	if !s.accounts.blocked(u.ID) {
		t.Fatal("not blocked")
	}
}

func TestAtOnce(t *testing.T) {
	c := counter{}
	if !c.enter("a", 2) || !c.enter("a", 2) || c.enter("a", 2) || !c.enter("b", 2) {
		t.Fatal("wrong count")
	}
	c.leave("a")
	if !c.enter("a", 2) {
		t.Fatal("nobody leaves")
	}
}

func TestWhatPlayersSay(t *testing.T) {
	message := func(kind byte, size int) []byte {
		return append(binary.LittleEndian.AppendUint32(nil, uint32(size)), append([]byte{kind}, make([]byte, max(0, size-1))...)...)
	}
	good := append(message(1, 40), message(5, 1)...)
	good = append(good, message(22, 9)...) // (a player's question in a hidden game)
	for cut := range good {
		c := cutter{}
		if !c.pass(good[:cut]) || !c.pass(good[cut:]) {
			t.Fatal("cut at", cut)
		}
	}
	for _, bad := range [][]byte{message(21, 20), message(23, 9), message(2, 5), message(1, 0), message(1, 65<<10), []byte("GET / HTTP/1.1\r\n")} {
		if c := (cutter{}); c.pass(bad) {
			t.Fatal(bad[:5])
		}
	}
	// the same kinds as Net.cpp has: a new one has to be looked at here
	b, err := os.ReadFile("../oc4core/Net.cpp")
	if err != nil {
		t.Skip(err)
	}
	kinds := regexp.MustCompile(`\bk[A-Z][A-Za-z]* = ([0-9]+)[,;]? *//`).FindAllSubmatch(b, -1)
	most := 0
	for _, k := range kinds {
		if n, _ := strconv.Atoi(string(k[1])); n > most && n < 100 {
			most = n
		}
	}
	// (24, kWatchSum, is the host's to a watcher, which never goes through here: no player may send it)
	if len(kinds) > 0 && most != 24 || slices.Contains(playerSays, 21) || slices.Contains(playerSays, 24) {
		t.Fatal("Net.cpp has other kinds of messages now:", most)
	}
}

func TestLists(t *testing.T) {
	if l := plain; !l.fit() || !l.leads("X", "X", false) || !l.leads("", "X", false) || l.leads("Y", "X", true) || l.leads("X", "Y", true) {
		t.Fatal("plain")
	}
	for name, l := range map[string]lists{
		"a map that is an option":  {Maps: []string{"--save"}},
		"a map with a second line": {Maps: []string{"Terra\n--save"}},
		"a map with a path":        {Maps: []string{"../Terra"}},
		"a type that is not one":   {Sizes: []named{{Type: "X\n--save"}}},
		"a leader that is not one": {Civs: []civ{{named: few[0], Leaders: []named{{Type: "x y"}}}}},
		"a long name":              {Speeds: []named{{Type: "X", Name: strings.Repeat("a", 121)}}},
		"many":                     {Timers: slices.Repeat(few, 41)},
	} {
		if l.fit() {
			t.Error(name)
		}
	}
	any := lists{Civs: []civ{{named: named{Type: "A"}, Leaders: []named{{Type: "L"}}}, {named: named{Type: "B"}}}}
	if !any.leads("L", "B", true) || any.leads("L", "B", false) || !any.leads("", "B", false) {
		t.Fatal("any leader")
	}
}

func TestVersions(t *testing.T) {
	_, _, open := setUp(t)
	b := open()
	if _, text := b.get("/api"); strings.TrimSpace(text) != `{"server":"dev","versions":[1]}` {
		t.Fatal(text)
	}
	if _, text := b.get("/api/me"); !strings.Contains(text, "404") {
		t.Fatal(text)
	}
}

// A game says which version of the program it was made with; one of a page that does not say, or made before, has none.
func TestGameVersion(t *testing.T) {
	s, _, open := setUp(t)
	host := open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	with := func(more string) string { return strings.Replace(aGame, `"Name":"a"`, `"Name":"a",`+more, 1) }
	host.wants("/api/v1/games", with(`"Rules":"203f74d93e9740b6","Version":"0.9.1"`), 200)
	host.says("/api/v1/games", `"Rules":"203f74d93e9740b6","Version":"0.9.1"`)
	host.wants("/api/v1/games", aGame, 200)
	host.says("/api/v1/games", `"Rules":"","Version":""`)
	host.wants("/api/v1/games", with(`"Rules":"203f","Version":"0.10.0+","Later":1`), 200) // (a build between two versions; what a later page may say)
	for _, bad := range []string{`"Rules":"203F"`, `"Rules":"x\n--save"`, `"Version":"0.9.1\n--save"`, `"Version":"new"`, `"Version":"<b>"`, `"Version":"1.2.3.4.5"`} {
		host.wants("/api/v1/games", with(bad), 400)
	}
	// as after a restart
	kept, all, err := openData(s.accounts.data)
	if err != nil || len(all.Games) != 3 || !slices.ContainsFunc(all.Games, func(g *game) bool { return g.Settings.Version == "0.9.1" && g.Settings.Rules == "203f74d93e9740b6" }) {
		t.Fatal(err, all)
	}
	kept.close()
}

func TestStoreBefore(t *testing.T) { // (a server's file of the time before a game kept its lists)
	s, _, _ := setUp(t)
	g := &game{ID: "ABCDEFGHIJ", Settings: settings{Map: "Terra"}, Seats: make([]seat, 2), Lists: plain}
	if err := s.games.store.game(g); err != nil {
		t.Fatal(err)
	}
	if all, err := s.games.store.read(); err != nil || len(all.Games) != 1 || !all.Games[0].Lists.leads("X", "X", false) {
		t.Fatal(all, err)
	}
	if _, err := s.games.store.db.Exec("ALTER TABLE games DROP COLUMN lists; ALTER TABLE games DROP COLUMN referee; PRAGMA user_version = 1"); err != nil {
		t.Fatal(err)
	}
	again, err := openStore(filepath.Join(s.games.data, "server.db"))
	if err != nil {
		t.Fatal(err)
	}
	defer again.close()
	if all, err := again.read(); err != nil || len(all.Games) != 1 || all.Games[0].Settings.Map != "Terra" || len(all.Games[0].Lists.Civs) != 0 {
		t.Fatal(all, err)
	}
}

// An update that was no good: the list of accounts and games, copied aside before it, is put back, also when the newer server has
// already given the file a form that the server before does not read.
func TestDataPutBack(t *testing.T) {
	data := t.TempDir()
	if err := keepData(data, false); err != nil { // (a server that has never run: nothing to keep, and no error)
		t.Fatal(err)
	}
	st, _, err := openData(data)
	if err != nil {
		t.Fatal(err)
	}
	st.close()
	if err := keepData(data, false); err != nil {
		t.Fatal(err)
	}
	st, _, _ = openData(data)
	if _, err := st.db.Exec("CREATE TABLE newer (x); PRAGMA user_version = 99"); err != nil {
		t.Fatal(err)
	}
	st.close()
	if _, _, err := openData(data); err == nil {
		t.Fatal("a newer file was opened")
	}
	if err := keepData(data, true); err != nil {
		t.Fatal(err)
	}
	st, _, err = openData(data)
	if err != nil {
		t.Fatal("the file that was put back does not open: ", err)
	}
	st.close()
	if err := keepData(t.TempDir(), true); err == nil {
		t.Fatal("put back with no copy")
	}
}
