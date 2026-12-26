package main

import (
	"fmt"
	"io"
	"net/http"
	"os"
	"strings"
	"testing"
	"time"
)

func TestOwnSaves(t *testing.T) {
	s, o, open := setUp(t)
	s.saves = newLimiter(1000, time.Second)
	host, anna, nobody := open(), open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	now := time.Now().UnixMilli()
	put := func(b browser, path string, at int64, save string, want int) {
		t.Helper()
		if code, text := b.post(fmt.Sprintf("/api/v1/saves?path=%s&time=%d", path, at), save); code != want {
			t.Fatal(path, code, text)
		}
	}
	const one = "single/Rom%20%C3%A6.CivBeyondSwordSave"
	put(nobody, one, now, "x", 401)
	put(anna, one, now, "first", 200)
	put(anna, one, now, "first", 200)
	put(anna, one, now+1, "second", 200) // (none is written over)
	for _, bad := range []string{"a.txt", "a%0A.CivBeyondSwordSave", strings.Repeat("a", 150) + ".CivBeyondSwordSave", ""} {
		put(anna, bad, now, "x", 400)
	}
	put(anna, "..%2F..%2Fserver.db.CivBeyondSwordSave", now, "x", 200) // (only a name, never a path here)
	put(anna, one, 5, "x", 400)
	put(anna, one, now, "", 400)
	put(anna, one, now, strings.Repeat("x", ownSaveMost+1), 400)
	id := s.accounts.all[1].ID
	files, _ := os.ReadDir(s.games.savesOf(id))
	if all := s.games.ownSaves(id); len(all) != 3 || len(files) != 3 || all[0].Path != "single/Rom æ.CivBeyondSwordSave" {
		t.Fatal(all)
	}
	newest := s.games.ownSaves(id)[0].ID
	anna.says("/api/v1/saves/"+newest, "second")
	host.says("/api/v1/saves/"+newest, "not here")
	host.says("/api/v1/saves", "[]")
	host.wants("/api/v1/saves/"+newest+"/delete", "{}", 404)
	anna.wants("/api/v1/saves/"+newest+"/delete", "{}", 200)
	// too many: the game's own go first, those saved by hand stay
	for i := range 120 {
		put(anna, fmt.Sprintf("single/auto/AutoSave_%d.CivBeyondSwordSave", i), now+int64(i), fmt.Sprint(i), 200)
	}
	all := s.games.ownSaves(id)
	hand := 0
	for _, x := range all {
		if !automatic(x.Path) {
			hand++
		}
	}
	if len(all) != savesKept || hand != 2 || !strings.Contains(all[0].Path, "_119") {
		t.Fatal(len(all), hand, all[0])
	}
	s.games.diskMost = 1
	s.games.disk.Store(1)
	put(anna, one, now+5, "no room", 400)
	s.games.diskMost = 1 << 30

	// forgotten: her account, saves and name are gone, the game she made goes on for who is in it
	anna.wants("/api/v1/games", aGame, 200)
	anna.wants("/api/v1/games", aGame, 200)
	at := "/api/v1/games/" + s.games.all[0].ID
	anna.wants(at+"/sit", `{"Seat":0,"Name":"Anna"}`, 200)
	host.wants(at+"/sit", `{"Seat":1,"Name":"Bo"}`, 200)
	host.wants("/api/v1/forget", "{}", 409)
	anna.wants("/api/v1/forget", "{}", 200)
	if _, err := os.Stat(s.games.savesOf(id)); err == nil || len(s.accounts.all) != 1 || len(s.games.all) != 1 || s.games.all[0].Seats[0].Name != "" || s.games.all[0].Maker != "" {
		t.Fatal("not forgotten", s.games.all)
	}
	if kept, err := s.accounts.store.read(); err != nil || len(kept.Accounts) != 1 || len(kept.Games) != 1 || kept.Games[0].Maker != "" {
		t.Fatal(kept, err)
	}
	if a, _ := anna.Get(anna.at + "/api/v1/saves"); a.StatusCode != 401 {
		t.Fatal("still signed in")
	}
}

func TestLeadsToThePage(t *testing.T) {
	_, _, open := setUp(t)
	b := open()
	for path, want := range map[string]string{"/?game=ABCDEFGHIJ": "https://games.example/?game=ABCDEFGHIJ&server=", "/multiplayer.html": "https://games.example/", "/?game=//x": ""} {
		c := *b.Client
		c.CheckRedirect = func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }
		a, err := c.Get(b.at + path)
		if err != nil {
			t.Fatal(err)
		}
		io.Copy(io.Discard, a.Body)
		a.Body.Close()
		if got := a.Header.Get("Location"); !strings.HasPrefix(got, want) || want == "" && got != "" {
			t.Fatal(path, got)
		}
	}
	if _, text := b.get("/openciv4.wasm"); !strings.Contains(text, "404") {
		t.Fatal(text[:50])
	}
}
