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
	"sync"
	"testing"
	"time"
)

const aGame = `{"Name":"a","Map":"Terra","Size":"X","Speed":"X","Difficulty":"X","Seats":2,"Civs":3,"Timer":-1}`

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
	anna.wants("/api/name", `{"Name":"<b>"}`, 400)
	anna.wants("/api/name", `{"Name":" Anna  B "}`, 200)
	anna.says("/api/me", `"name":"Anna B"`)
	anna.says("/api/me", `"creates":"ask"`)
	anna.wants("/api/games", aGame, 403)
	anna.wants("/api/ask", `{}`, 200)
	anna.wants("/api/ask", `{}`, 409)
	anna.says("/api/me", `"creates":"asked"`)
	host.says("/api/me", `"asking":1`)
	id := s.accounts.all[1].ID
	anna.wants("/api/admin/accounts/"+id, `{"Creates":"yes"}`, 403)
	anna.wants("/api/admin/options", `{"Creates":"all","Made":3,"Running":1}`, 403)
	host.wants("/api/admin/accounts/"+id, `{"Creates":"yes","MostMade":1}`, 200)
	anna.wants("/api/games", aGame, 200)
	anna.wants("/api/games", aGame, 400)
	host.wants("/api/admin/accounts/"+id, `{"Creates":"no"}`, 200)
	anna.wants("/api/games", aGame, 403)
	anna.wants("/api/ask", `{}`, 409)
	host.wants("/api/admin/options", `{"Creates":"nobody","Made":3,"Running":1}`, 400)
	host.wants("/api/admin/options", `{"Creates":"all","Made":2,"Running":1}`, 200)
	host.wants("/api/admin/accounts/"+id, `{"Creates":""}`, 200)
	anna.wants("/api/games", aGame, 200)
	anna.wants("/api/games", aGame, 400)
	host.wants("/api/admin/options", `{"Creates":"admins","Made":2,"Running":1}`, 200)
	anna.says("/api/me", `"creates":"no"`)
	host.wants("/api/games", aGame, 200)
	// as after a restart
	kept, all, err := openData(s.accounts.data)
	if err != nil || all.Options.Creates != "admins" || len(all.Games) != 3 || len(all.Games[0].Seats) != 2 || all.Accounts[1].Name != "Anna B" {
		t.Fatal(err, all)
	}
	kept.close()
}

// (one game a player runs at once: another of theirs makes room when nobody is in it)
func TestRoom(t *testing.T) {
	s, _, _ := setUp(t)
	a := s.games
	a.most, a.limits = 2, func(string) (int, int) { return 0, 1 }
	run := func() *running {
		r := &running{ended: make(chan struct{})}
		return r
	}
	add := func(id, maker string, here bool) *game {
		g := &game{ID: id, Maker: maker, run: run(), status: &status{}}
		if here {
			g.used = time.Now()
		}
		r := g.run
		r.input = closer(func() { g.mu.Lock(); g.run = nil; g.mu.Unlock(); close(r.ended) })
		a.all = append(a.all, g)
		return g
	}
	fresh := func(maker string) error {
		g := &game{ID: "NEW" + maker, Maker: maker}
		a.all = append(a.all, g)
		_, err := a.startIn(g)
		return err
	}
	mine := add("A", "me", true)
	if err := fresh("me"); err == nil || !strings.Contains(err.Error(), "Another game") {
		t.Fatal(err)
	}
	mine.used = time.Time{}
	if err := fresh("me"); err == nil || !strings.Contains(err.Error(), "could not be started") || mine.run != nil {
		t.Fatal(err) // (there was room: only the program is not there)
	}
	add("B", "x", true)
	add("C", "y", true)
	if err := fresh("z"); err == nil || !strings.Contains(err.Error(), "2 games") {
		t.Fatal(err)
	}
}

type closer func()

func (c closer) Close() error { c(); return nil }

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
	anna.wants("/api/games", aGame, 200)
	g := s.games.all[0]
	save := filepath.Join(s.games.folder(g), "game.CivBeyondSwordSave")
	os.MkdirAll(filepath.Dir(save), 0o700)
	os.WriteFile(save, []byte("a save"), 0o600)
	anna.wants("/api/admin/backups", `{}`, 403)
	name := strings.Trim(strings.TrimSpace(host.wants("/api/admin/backups", `{}`, 200)), `"`)
	if _, text := anna.get("/api/admin/backups/" + name); !strings.Contains(text, "Only an administrator") {
		t.Fatal(text)
	}
	_, packed := host.get("/api/admin/backups/" + name)
	if _, text := host.get("/api/admin/backups/..%2Fserver.db"); strings.Contains(text, "SQLite") {
		t.Fatal("any file is given")
	}

	// into a new server, by somebody the copy does not know as an administrator
	n, o2, open2 := setUp(t)
	o2.steam = "76561190000000002"
	eve := open2()
	eve.setsUp(n)
	eve.signsIn("steam", "/")
	eve.wants("/api/games", aGame, 200)
	eve.wants("/api/admin/restore", packed, 200)
	eve.says("/api/me", `"admin":true`)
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
		if text := eve.wants("/api/admin/restore", b.String(), 400); !strings.Contains(text, why) {
			t.Fatal(text)
		}
	}
	eve.wants("/api/admin/restore", "rubbish", 400)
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
		b.wants("/api/setup", `{"Key":"x"}`, 403)
	}
	b.wants("/api/setup", `{"Key":"x"}`, 429)
}

func TestDoor(t *testing.T) {
	toGame, fromLobby := io.Pipe()
	toLobby, fromGame := io.Pipe()
	d := openDoor(fromLobby, toLobby, func() {})
	piece := func(kind byte, channel uint32, data string) []byte {
		b := binary.LittleEndian.AppendUint32([]byte{kind}, channel)
		return append(binary.LittleEndian.AppendUint32(b, uint32(len(data))), data...)
	}
	next := func() (byte, uint32, string) {
		head := make([]byte, 9)
		io.ReadFull(toGame, head)
		data := make([]byte, binary.LittleEndian.Uint32(head[5:]))
		io.ReadFull(toGame, data)
		return head[0], binary.LittleEndian.Uint32(head[1:]), string(data)
	}
	link := make(chan io.ReadWriteCloser)
	go func() { l, _ := d.connect(); link <- l }()
	kind, id, _ := next()
	l := <-link
	if kind != doorOpened || id != 1 {
		t.Fatal(kind, id)
	}
	go l.Write([]byte("hello"))
	if kind, id, text := next(); kind != doorData || id != 1 || text != "hello" {
		t.Fatal(kind, id, text)
	}
	go func() {
		fromGame.Write(piece(doorData, 9, "for nobody"))
		fromGame.Write(piece(doorData, 1, "back"))
		fromGame.Write(piece(doorClosed, 1, ""))
	}()
	if b, err := io.ReadAll(l); err != nil || string(b) != "back" {
		t.Fatal(string(b), err)
	}
	// a game that talks rubbish loses its link, no more
	go func() { l, _ := d.connect(); link <- l }()
	next()
	l = <-link
	go fromGame.Write(bytes.Repeat([]byte{255}, 100))
	if _, err := l.Read(make([]byte, 1)); err != io.EOF {
		t.Fatal(err)
	}
	if _, err := d.connect(); err == nil {
		t.Fatal("the link is still there")
	}
	fromGame.Close()
	<-d.over
}

// (as the review of 2026-12-26 found them)
func TestGameTakenOver(t *testing.T) {
	// it no longer listens: it is ended, and nobody waits for it
	s, _, _ := setUp(t)
	_, never := io.Pipe()
	stuck := make(chan struct{})
	killed := sync.OnceFunc(func() { close(stuck); never.Close() })
	d := openDoor(never, strings.NewReader(""), killed)
	g := &game{ID: "A", Seats: []seat{{Owner: "x", Name: "x"}}, run: &running{order: d.order}}
	s.games.all = append(s.games.all, g)
	go s.games.stand(g, 0)
	time.Sleep(50 * time.Millisecond)
	listed := make(chan bool)
	go func() { s.games.list(nil, ""); listed <- true }()
	select {
	case <-listed:
	case <-time.After(time.Second):
		t.Fatal("the lobby waits for a game")
	}
	select {
	case <-stuck:
	case <-time.After(doorSlow + 2*time.Second):
		t.Fatal("not ended")
	}
	// many pieces of nothing, or of next to nothing
	p := &guest{}
	p.changed.L = &p.mu
	for range 1000 {
		p.take(nil)
	}
	if len(p.waiting) != 0 {
		t.Fatal("empty pieces are kept")
	}
	for range doorWaits/doorPiece + 1 {
		p.take([]byte{1})
	}
	if !p.ended || len(p.waiting) != 0 {
		t.Fatal("no end to small pieces")
	}
	// its folder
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
	for i := range 3 {
		tidy(filepath.Dir(at(i)))
	}
	if left, _ := filepath.Glob(filepath.Join(s.games.data, "games", "*", "*")); len(left) != 1 || left[0] != at(2) {
		t.Fatal(left)
	}
}

func TestSignedInTooOften(t *testing.T) {
	s, _, _ := setUp(t)
	var last string
	for i := range 30 {
		var err error
		if last, err = s.accounts.signIn("steam", "76561190000000001", "", "", i == 0); err != nil {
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
	for cut := range good {
		c := cutter{}
		if !c.pass(good[:cut]) || !c.pass(good[cut:]) {
			t.Fatal("cut at", cut)
		}
	}
	for _, bad := range [][]byte{message(21, 20), message(2, 5), message(1, 0), message(1, 65<<10), []byte("GET / HTTP/1.1\r\n")} {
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
	if len(kinds) > 0 && most != 21 || slices.Contains(playerSays, 21) {
		t.Fatal("Net.cpp has other kinds of messages now:", most)
	}
}
