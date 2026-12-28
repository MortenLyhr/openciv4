package main

import (
	"encoding/json"
	"slices"
	"strings"
	"testing"
	"time"
)

// A hidden game: nobody but a referee hosts it, whoever made it and however, and the list tells nobody who the others are.
func TestSecretGame(t *testing.T) {
	s, o, open := setUp(t)
	host, anna := open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	host.says("/api/v1/me", `"secret":true`) // (the lobby offers it only then)
	made := strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Secret":true`, 1)
	made = strings.Replace(made, `"Lists":{`, `"Lists":{"civs":[{"type":"CIV","name":"Rome","leaders":[{"type":"LEAD","name":"Caesar"}]}],`, 1)
	var id string
	json.Unmarshal([]byte(host.wants("/api/v1/games", made, 200)), &id)
	g := s.games.get(id)
	if g == nil || !g.Settings.Referee || !g.Settings.Secret {
		t.Fatal(id, g)
	}
	host.wants("/api/v1/games/"+id+"/sit", `{"Seat":0,"Name":"H","Civ":"CIV","Leader":"LEAD"}`, 200)
	host.says("/api/v1/games", `"plays":"Caesar, Rome"`)
	g.status = &status{Turn: 7}
	json.Unmarshal([]byte(`{"turn":7,"seats":[{"seat":0,"score":123,"civ":"Rome","leader":"Caesar","state":"here"}]}`), g.status)
	host.says("/api/v1/games", `"score":123`)
	anna.says("/api/v1/games", `"turn":7`)
	if _, text := anna.get("/api/v1/games"); strings.Contains(text, `"score":123`) || strings.Contains(text, `"plays":"Caesar`) || strings.Contains(text, `"civ":"CIV"`) {
		t.Fatal(text)
	}
	begin, _ := s.games.beginning(g)
	if !slices.Contains(strings.Split(begin, "\n"), "--secret") {
		t.Fatal(begin)
	}
	// (all the others are as they were, and a page that knows nothing of it makes such ones)
	json.Unmarshal([]byte(host.wants("/api/v1/games", aGame, 200)), &id)
	g = s.games.get(id)
	if begin, _ = s.games.beginning(g); g.Settings.Secret || g.Settings.Referee || strings.Contains(begin, "--secret") {
		t.Fatal(begin)
	}
}

func TestSecretGameHasNoOtherHost(t *testing.T) {
	x := sitDown(t, 2)
	x.game.Settings.Referee, x.game.Settings.Secret = true, true
	a, b := x.comes(0, "none"), x.comes(1, "none")
	r := x.comes(refereeSeat, "none")
	x.says(r, "stand hosting 1")
	x.says(a, "stand playing")
	x.says(b, "stand playing")
	x.leave(r)
	x.later(hostAway + time.Second)
	x.says(a, "vote 0")
	x.says(b, "vote 0")
	x.says(a, "stand hosting 2")
	x.later(time.Hour)
	if x.host != -1 || x.up || x.votes != nil {
		t.Fatal(x.host, x.up, x.votes)
	}
}

// Who is blocked is no referee any more: neither the place nor the key of their program stays.
func TestBlockedRefereeIsGone(t *testing.T) {
	s, o, open := setUp(t)
	host, anna := open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	var id string
	json.Unmarshal([]byte(host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Secret":true`, 1), 200)), &id)
	g := s.games.get(id)
	anna.wants("/api/v1/games/"+id+"/referee/sit", `{"Name":"Anna"}`, 200)
	anna.wants("/api/v1/games/"+id+"/referee", `{}`, 200)
	if s.games.judge(g) == "" || g.Referee == "" {
		t.Fatal("no referee")
	}
	who := s.games.judge(g)
	host.wants("/api/v1/admin/accounts/"+who, `{"Blocked":true}`, 200)
	if s.games.judge(g) != "" || g.Referee != "" {
		t.Fatal("still the referee")
	}
}
