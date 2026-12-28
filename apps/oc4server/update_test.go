package main

import (
	"context"
	"net/http"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"

	"github.com/coder/websocket"
)

const newer = `{"Rules":"ffffffffffffffff","Version":"0.10.0"}`

func TestUpdate(t *testing.T) {
	s, o, open := setUp(t)
	host, anna := open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	a := s.games
	a.began = time.Now().Add(-lostWait)
	host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Rules":"203f74d93e9740b6","Version":"0.9.4","Edition":7,"Before":{"Rules":"ab"}`, 1), 200)
	g := a.all[0]
	if g.Settings.Edition != 0 || g.Settings.Before != nil {
		t.Fatal("what an update keeps is taken from who makes a game", g.Settings)
	}
	at := "/api/v1/games/" + g.ID
	read := func(file string) string { b, _ := os.ReadFile(file); return string(b) }
	is := func(version string, edition int, save string) {
		t.Helper()
		if g.Settings.Version != version || g.Settings.Edition != edition || read(a.saved(g)) != save {
			t.Fatalf("%s, %d times updated, save %q", g.Settings.Version, g.Settings.Edition, read(a.saved(g)))
		}
	}
	host.wants(at+"/sit", `{"Seat":0,"Name":"Host"}`, 200)
	host.wants(at+"/start", `{}`, 200)
	for turn, save := range []string{"zero", "one", "two"} {
		if err := a.keepSave(g, turn, []byte(save)); err != nil {
			t.Fatal(err)
		}
	}

	// who may, and what fits
	anna.wants(at+"/update", newer, 403)
	anna.wants(at+"/back", `{}`, 403)
	host.wants(at+"/back", `{}`, 409)
	for _, bad := range []string{`{}`, `{"Rules":"ff"}`, `{"Rules":"x\n","Version":"1.0"}`, `{"Rules":"ff","Version":"new"}`, `{"Rules":"ff","Version":"1.0","ModSum":"--save"}`, `{"Rules":"203f74d93e9740b6","Version":"0.9.5"}`} {
		host.wants(at+"/update", bad, 409)
	}
	is("0.9.4", 0, "two")

	// not while a player is in it, nor right after their link broke; at once when they left
	room, err := a.open(g, 0)
	if err != nil {
		t.Fatal(err)
	}
	in := func() *guest {
		p := &guest{seat: 0, name: "Host", out: newOutbox(), end: func() {}}
		if !room.join(p) {
			t.Fatal("not let in")
		}
		return p
	}
	p := in()
	if text := host.wants(at+"/update", newer, 409); !strings.Contains(text, "Somebody is in the game") {
		t.Fatal(text)
	}
	room.leave(p)
	if text := host.wants(at+"/update", newer, 409); !strings.Contains(text, "may come back") {
		t.Fatal(text)
	}
	room.lost = time.Now().Add(-lostWait)
	p = in()
	room.hear(p, kindOrder, 0, []byte("leave"))
	room.leave(p)
	is("0.9.4", 0, "two")

	host.wants(at+"/update", newer, 200)
	is("0.10.0", 1, "two")
	if b := g.Settings.Before; b == nil || b.Version != "0.9.4" || b.Turn != 2 || read(a.before(g, 1)) != "two" {
		t.Fatal(b)
	}
	host.says("/api/v1/games", `"Before":{"Rules":"203f74d93e9740b6","Version":"0.9.4"`)
	host.says("/api/v1/games", `"updates":true`)
	anna.says("/api/v1/games", `"updates":false`)
	if room.join(p) {
		t.Fatal("into the room of before")
	}

	// a page that has the game as it was is told, and not let in; one that knows it is
	link := func(query string) (*websocket.Conn, *http.Response, error) {
		return websocket.Dial(context.Background(), strings.Replace(host.at, "http", "ws", 1)+"/api/v1/play/"+g.ID+query, &websocket.DialOptions{HTTPClient: host.Client, Subprotocols: []string{keyWord}})
	}
	for _, query := range []string{"", "?edition=0", "?edition=2", "?edition=x"} {
		c, _, err := link(query)
		if err != nil {
			t.Fatal(err)
		}
		_, b, err := c.Read(context.Background())
		if err != nil || !strings.Contains(string(b), "refused This game was updated.") || !strings.HasSuffix(string(b), "end") {
			t.Fatalf("%q: %q %v", query, b, err)
		}
		if _, _, err := c.Read(context.Background()); err == nil {
			t.Fatal("the link stays")
		}
	}
	if r := g.playing(); r != nil {
		t.Fatal("a room for who is turned away")
	}
	c, _, err := link("?edition=1")
	if err != nil {
		t.Fatal(err)
	}
	for range 100 {
		if r := g.playing(); r != nil && r.count() == 1 {
			break
		}
		time.Sleep(10 * time.Millisecond)
	}
	if r := g.playing(); r == nil || r.count() != 1 {
		t.Fatal("not let in")
	}
	host.wants(at+"/back", `{}`, 409)
	c.CloseNow()
	g.stop(false)

	// played on with the new one, then back, and there again: nothing is lost
	a.keepSave(g, 3, []byte("three"))
	host.wants(at+"/back", `{}`, 200)
	is("0.9.4", 2, "two")
	if got := a.turnSaves(g); !slices.Equal(got, []int{0, 1, 2}) {
		t.Fatal(got)
	}
	host.wants(at+"/back", `{}`, 200)
	is("0.10.0", 3, "three")
	host.wants(at+"/back", `{}`, 200)
	is("0.9.4", 4, "two")

	// two updates without a turn between them: back is to what was played
	host.wants(at+"/update", newer, 200)
	host.wants(at+"/update", `{"Rules":"eeeeeeeeeeeeeeee","Version":"0.11.0"}`, 200)
	is("0.11.0", 6, "two")
	if g.Settings.Before.Version != "0.9.4" || !slices.Equal(a.beforeFiles(g.ID), []string{"before-6.CivBeyondSwordSave"}) {
		t.Fatal(g.Settings.Before, a.beforeFiles(g.ID))
	}

	// as after a restart, and in a copy of the server
	kept, all, err := openData(a.data)
	if err != nil || all.Games[0].Settings.Edition != 6 || all.Games[0].Settings.Before.Version != "0.9.4" {
		t.Fatal(err, all.Games)
	}
	kept.close()
	name := strings.Trim(strings.TrimSpace(host.wants("/api/v1/admin/backups", `{}`, 200)), `"`)
	_, packed := host.get("/api/v1/admin/backups/" + name)
	n, _, open2 := setUp(t)
	eve := open2()
	eve.setsUp(n)
	eve.signsIn("steam", "/")
	eve.wants("/api/v1/admin/restore", packed, 200)
	if g := n.games.all[0]; g.Settings.Edition != 6 || read(n.games.before(g, 6)) != "two" {
		t.Fatal(g.Settings)
	}
}

func TestUpdateFails(t *testing.T) {
	s, _, open := setUp(t)
	host, a := open(), s.games
	host.setsUp(s)
	host.signsIn("steam", "/")
	host.wants("/api/v1/games", aGame, 200)
	host.wants("/api/v1/games", aGame, 200)
	g := a.all[0]
	at := "/api/v1/games/" + g.ID
	a.keepSave(g, 5, []byte("five"))
	if text := host.wants(at+"/update", newer, 409); !strings.Contains(text, "just started") { // (its players may be on their way back)
		t.Fatal(text)
	}
	a.began = time.Now().Add(-lostWait)
	same := func(what string) {
		t.Helper()
		if g.Settings.Edition != 0 || g.Settings.Before != nil || g.Settings.Version != "" || len(a.beforeFiles(g.ID)) > 0 {
			t.Fatal(what, g.Settings, a.beforeFiles(g.ID))
		}
		if b, _ := os.ReadFile(a.saved(g)); string(b) != "five" {
			t.Fatal(what, string(b))
		}
	}
	// the database does not take it
	a.store.db.Exec("CREATE TRIGGER no BEFORE INSERT ON games BEGIN SELECT RAISE(ABORT, 'full'); END")
	if text := host.wants(at+"/update", newer, 409); !strings.Contains(text, "is as it was") {
		t.Fatal(text)
	}
	same("no database")
	if all, err := a.store.read(); err != nil || len(all.Games) != 2 || all.Games[0].Settings.Edition != 0 {
		t.Fatal(all, err)
	}
	a.store.db.Exec("DROP TRIGGER no")
	// the save of now cannot be kept
	os.MkdirAll(filepath.Join(a.folder(g), "before-1.CivBeyondSwordSave.part"), 0o700)
	host.wants(at+"/update", newer, 409)
	os.Remove(filepath.Join(a.folder(g), "before-1.CivBeyondSwordSave.part"))
	same("no disk")
	host.wants(at+"/update", newer, 200)

	// back, and the database does not take it: with the save it has now
	a.keepSave(g, 6, []byte("six"))
	a.store.db.Exec("CREATE TRIGGER no BEFORE INSERT ON games BEGIN SELECT RAISE(ABORT, 'full'); END")
	host.wants(at+"/back", `{}`, 409)
	if b, _ := os.ReadFile(a.saved(g)); string(b) != "six" || g.Settings.Version != "0.10.0" || g.Settings.Edition != 1 || g.Settings.Before == nil {
		t.Fatal(string(b), g.Settings)
	}
	if b, _ := os.ReadFile(a.before(g, 1)); string(b) != "five" || len(a.turnSaves(g)) != 2 {
		t.Fatal(string(b), a.turnSaves(g))
	}
	a.store.db.Exec("DROP TRIGGER no")

	// a game that has not begun has no save to keep, and nothing to go back to
	g = a.all[1]
	host.wants("/api/v1/games/"+g.ID+"/update", newer, 200)
	host.wants("/api/v1/games/"+g.ID+"/back", `{}`, 409)
	if g.Settings.Version != "0.10.0" || g.Settings.Before != nil {
		t.Fatal(g.Settings)
	}
}

// A hidden game that is updated, and put back: every save of it stays locked, with the key it had, and who may be its referee or play in it is as before.
func TestUpdateOfAHiddenGame(t *testing.T) {
	s, o, open := setUp(t)
	host, anna, rita := open(), open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	o.steam = "76561190000000003"
	rita.signsIn("steam", "/")
	a := s.games
	a.began = time.Now().Add(-lostWait)
	host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Secret":true,"Rules":"203f74d93e9740b6","Version":"0.9.4"`, 1), 200)
	g := a.all[0]
	at := "/api/v1/games/" + g.ID
	host.wants(at+"/sit", `{"Seat":0,"Name":"Host"}`, 200)
	anna.wants(at+"/sit", `{"Seat":1,"Name":"Anna"}`, 200)
	host.wants(at+"/start", `{}`, 200)
	anna.wants(at+"/stand", `{"Seat":1}`, 200)
	rita.wants(at+"/referee/sit", `{"Name":"Rita"}`, 200)
	host.wants(at+"/referee/accept", `{"Name":"Rita"}`, 200)
	rita.wants(at+"/referee", `{}`, 200)
	lock, judge, knew, played, link := slices.Clone(g.Lock), g.Judge, slices.Clone(g.Knew), slices.Clone(g.Played), g.Referee
	is := func(version, save string) {
		t.Helper()
		if _, given := a.beginning(g); g.Settings.Version != version || string(given) != save {
			t.Fatal(g.Settings.Version, string(given))
		}
		saves := 0
		filepath.Walk(filepath.Join(a.data, "games"), func(name string, about os.FileInfo, _ error) error {
			if b, _ := os.ReadFile(name); !about.IsDir() && strings.HasSuffix(name, "Save") {
				if saves++; !strings.HasPrefix(string(b), lockedSave) || strings.Contains(string(b), "the map") {
					t.Fatal(name, "is not locked")
				}
			}
			return nil
		})
		if saves < 2 {
			t.Fatal("only", saves, "saves")
		}
		all, err := a.store.read()
		if err != nil || len(all.Games) != 1 {
			t.Fatal(err)
		}
		for _, g := range []*game{g, all.Games[0]} { // (now, and after a new start of the server)
			if !g.Settings.Secret || !g.Settings.Referee || !slices.Equal(g.Lock, lock) || g.Judge != judge || !slices.Equal(g.Knew, knew) || !slices.Equal(g.Played, played) || g.Referee != link {
				t.Fatal(g)
			}
		}
		rita.wants(at+"/sit", `{"Seat":1,"Name":"Rita"}`, 409)
		anna.wants(at+"/referee/sit", `{"Name":"Anna"}`, 409)
		host.wants(at+"/referee", `{}`, 403)
		for _, b := range []browser{host, anna, rita} {
			if _, text := b.get("/api/v1/games"); strings.Contains(text, "the map") || strings.Contains(strings.ToLower(text), `"lock":`) {
				t.Fatal(text)
			}
		}
		// (and nobody but the referee hosts it)
		room, err := a.open(g, g.Settings.Edition)
		if err != nil {
			t.Fatal(err)
		}
		p := &guest{seat: 0, name: "Host", out: newOutbox(), end: func() {}}
		if !room.join(p) || room.host == 0 {
			t.Fatal("a player hosts it")
		}
		room.leave(p)
		room.lost = time.Now().Add(-2 * lostWait)
	}
	for turn, save := range []string{"the map 0", "the map 1"} {
		if err := a.keepSave(g, turn, []byte(save)); err != nil {
			t.Fatal(err)
		}
	}
	is("0.9.4", "the map 1")
	rita.wants(at+"/update", newer, 403) // (sees everything, and still does not run it)
	host.wants(at+"/update", newer, 200)
	is("0.10.0", "the map 1")
	if err := a.keepSave(g, 2, []byte("the map 2")); err != nil {
		t.Fatal(err)
	}
	is("0.10.0", "the map 2")
	host.wants(at+"/back", `{}`, 200)
	is("0.9.4", "the map 1")
	host.wants(at+"/back", `{}`, 200)
	is("0.10.0", "the map 2")
}

// A server with no room for one more game says so to a page that opens it. A game that runs in a page, whose link broke, is not ended by that: it tries again
func TestNoRoomIsSaid(t *testing.T) {
	s, _, open := setUp(t)
	host := open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	host.wants("/api/v1/games", strings.Replace(aGame, `"Seats":2`, `"Seats":1`, 1), 200)
	g := s.games.all[0]
	host.wants("/api/v1/games/"+g.ID+"/sit", `{"Seat":0,"Name":"Host"}`, 200)
	s.games.most = 0
	say := func(how string) (string, error) {
		late, done := context.WithTimeout(context.Background(), 5*time.Second)
		defer done()
		c, _, err := websocket.Dial(late, strings.Replace(host.at, "http", "ws", 1)+"/api/v1/play/"+g.ID, &websocket.DialOptions{HTTPClient: host.Client, Subprotocols: []string{keyWord}})
		if err != nil {
			t.Fatal(err)
		}
		defer c.CloseNow()
		o := newOutbox()
		o.put(kindOrder, 0, []byte("stand "+how))
		c.Write(late, websocket.MessageBinary, o.take())
		_, b, err := c.Read(late)
		return string(b), err
	}
	if b, err := say("none"); err != nil || !strings.Contains(b, "refused 0 games are being played") || !strings.HasSuffix(b, "end") {
		t.Fatalf("%q %v", b, err)
	}
	if b, err := say("playing"); err == nil {
		t.Fatalf("a running game hears %q", b)
	}
}
