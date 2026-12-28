package main

import (
	"bytes"
	"encoding/json"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"
)

// Somebody signed in is a hidden game's referee, and never one of its players; whoever that is, the server has what the game goes on from.
func TestRefereeSignedIn(t *testing.T) {
	s, o, open := setUp(t)
	host, anna, bo := open(), open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	o.steam = "76561190000000003"
	bo.signsIn("steam", "/")
	var id string
	json.Unmarshal([]byte(host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Secret":true`, 1), 200)), &id)
	g, at := s.games.get(id), "/api/v1/games/"+id
	host.wants(at+"/sit", `{"Seat":0,"Name":"H"}`, 200)
	host.wants(at+"/referee/sit", `{"Name":"H"}`, 409) // (plays)
	host.wants(at+"/referee", `{}`, 403)               // (the link shows everything)
	anna.wants(at+"/referee/sit", `{"Name":"<b>"}`, 409)
	anna.wants(at+"/referee/sit", `{"Name":"Anna"}`, 200)
	bo.wants(at+"/referee/sit", `{"Name":"Bo"}`, 409)
	bo.wants(at+"/referee/stand", `{}`, 403)
	anna.wants(at+"/sit", `{"Seat":1,"Name":"Anna"}`, 409)
	bo.says("/api/v1/games", `"referee":{"accepted":false,"here":false,"knew":false,"mine":false,"name":"Anna","substitutes":[],"substitutesMost":2,"taken":true}`)
	anna.says("/api/v1/games", `"mine":true,"name":"Anna"`)
	host.wants(at+"/start", `{}`, 200)
	anna.wants(at+"/enter", `{}`, 200)
	// (nothing of it before who made the game has accepted them)
	anna.wants(at+"/referee", `{}`, 403)
	if _, text := anna.get("/api/v1/play/" + id); !strings.Contains(text, "not accepted you") {
		t.Fatal(text)
	}
	anna.wants(at+"/referee/accept", `{"Name":"Anna"}`, 403)
	host.wants(at+"/referee/accept", `{"Name":"Bo"}`, 409)
	host.wants(at+"/referee/accept", `{"Name":"Anna"}`, 200)
	host.says("/api/v1/games", `"referee":{"accepted":true,`)
	if _, text := bo.get("/api/v1/games"); strings.Contains(strings.ToLower(text), "lock\":\"") {
		t.Fatal(text)
	}
	anna.wants(at+"/referee/stand", `{}`, 200)
	anna.wants(at+"/referee/sit", `{"Name":"Anna"}`, 200)
	anna.wants(at+"/referee", `{}`, 200)
	host.wants(at+"/referee/stand", `{}`, 200) // (who made it frees the place)
	if g.Referee != "" || g.Judge != "" {
		t.Fatal("the link still opens it")
	}
	anna.wants(at+"/sit", `{"Seat":1,"Name":"Anna"}`, 409)
	bo.wants(at+"/referee/sit", `{"Name":"Bo"}`, 200)

	// its saves lie here locked, and any referee is given them as they were
	save := bytes.Repeat([]byte("the map of all "), 100)
	for turn := range 3 {
		if err := s.games.keepSave(g, turn, append(save, byte(turn))); err != nil {
			t.Fatal(err)
		}
	}
	filepath.Walk(s.games.folder(g), func(name string, about os.FileInfo, _ error) error {
		if b, _ := os.ReadFile(name); !about.IsDir() && (bytes.Contains(b, []byte("the map")) || !bytes.HasPrefix(b, []byte(lockedSave))) {
			t.Fatal(name, "is not locked")
		}
		return nil
	})
	if _, given := s.games.beginning(g); !bytes.Equal(given, append(save, 2)) {
		t.Fatal(len(given))
	}
	s.games.dropSave(g, 2)
	if _, given := s.games.beginning(g); !bytes.Equal(given, append(save, 1)) {
		t.Fatal(len(given))
	}
	// (after a new start of the server, and from a copy of it, too)
	all, err := s.games.store.read()
	if err != nil || fits(all) != nil {
		t.Fatal(err, fits(all))
	}
	again := all.Games[slices.IndexFunc(all.Games, func(o *game) bool { return o.ID == id })]
	if !bytes.Equal(again.Lock, g.Lock) || again.Judge != g.Judge || again.JudgeName != "Bo" || !slices.Equal(again.Knew, g.Knew) || len(again.Knew) != 1 {
		t.Fatal(again)
	}
	if _, given := s.games.beginning(again); !bytes.Equal(given, append(save, 1)) {
		t.Fatal(len(given))
	}
	s.forget(g.Judge)
	if g.Judge != "" {
		t.Fatal("somebody forgotten referees")
	}
	s.games.remove(g)
	if all, _ = s.games.store.read(); len(all.Games) != 0 {
		t.Fatal(all.Games)
	}
	// (an ordinary game's saves are as ever)
	json.Unmarshal([]byte(host.wants("/api/v1/games", aGame, 200)), &id)
	g = s.games.get(id)
	s.games.keepSave(g, 1, save)
	if b, _ := os.ReadFile(s.games.saved(g)); !bytes.Equal(b, save) {
		t.Fatal("changed")
	}
	anna.wants("/api/v1/games/"+id+"/referee/sit", `{"Name":"Anna"}`, 409)
	host.says("/api/v1/games", `"referee":null`)
}

// Two of them at once: the one before hears why it is out, and nothing it says counts any more.
func TestRefereeTakenOver(t *testing.T) {
	x := sitDown(t, 1)
	x.game.Settings.Referee = true
	a := x.comes(refereeSeat, "none")
	x.says(a, "stand hosting 1")
	a.out.heard()
	b := x.comes(refereeSeat, "none")
	if heard := a.out.heard(); len(heard) == 0 || !strings.HasPrefix(heard[len(heard)-1], "refused ") {
		t.Fatal(heard)
	}
	x.says(a, "save 3 1") // (its link is not broken off before it has read that)
	x.hear(a, kindData, 0, []byte("x"))
	if x.here[refereeSeat] != b || x.save != nil {
		t.Fatal(x.save)
	}
	x.later(time.Second)
	if x.host != refereeSeat {
		t.Fatal(x.host)
	}
}
