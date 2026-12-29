package main

import (
	"encoding/json"
	"slices"
	"strings"
	"testing"
	"time"
)

// (a game only a referee hosts, three playing, the referee hosting; two substitutes in line)
func refereed(t *testing.T) (x *table, ref, a, b, c *guest, promoted *[]string) {
	x = sitDown(t, 3)
	x.game.Settings.Referee = true
	subs := []substitute{{"s1", "Sub One"}, {"s2", "Sub Two"}}
	promoted = &[]string{}
	x.subs = func() []substitute { return slices.Clone(subs) }
	x.promote = func(account string) bool {
		*promoted = append(*promoted, account)
		subs = slices.DeleteFunc(subs, func(s substitute) bool { return s.Account == account })
		return true
	}
	a, b, c = x.comes(0, "none"), x.comes(1, "none"), x.comes(2, "none")
	ref = x.comes(refereeSeat, "none")
	x.says(ref, "stand hosting 1")
	for _, g := range []*guest{a, b, c} {
		x.says(g, "stand playing")
	}
	for _, g := range []*guest{ref, a, b, c} {
		g.out.heard()
	}
	return
}

func (x *table) standsBy(account string) *guest {
	x.Helper()
	g := &guest{standby: true, account: account, out: newOutbox()}
	g.end = func() { x.ended[g] = true }
	if !x.join(g) {
		x.Fatal("not let in")
	}
	x.says(g, "stand none")
	return g
}

// (the last of what was heard that begins so)
func lastOf(g *guest, begins string) string {
	said := ""
	for _, s := range g.out.heard() {
		if strings.HasPrefix(s, begins) {
			said = s
		}
	}
	return said
}

// The referee's page is gone: a minute later more than half of the players choose one who stands by, who is the referee then.
func TestSubstituteChosen(t *testing.T) {
	x, ref, a, b, c, promoted := refereed(t)
	s1, s2 := x.standsBy("s1"), x.standsBy("s2")
	x.leave(ref)
	gone := time.Now().Add(hostAway + time.Second)
	x.mu.Lock()
	x.look(gone)
	x.mu.Unlock()
	if got := lastOf(b, "substitutes"); got != "substitutes 60 2 - wait:0 1:0:Sub\u00a0One 2:0:Sub\u00a0Two" {
		t.Fatal(got)
	}
	x.says(b, "substitute 2")
	x.says(c, "substitute 2")
	x.says(a, "substitute wait")
	if got := lastOf(a, "substitutes"); !strings.HasSuffix(got, " wait wait:1 1:0:Sub\u00a0One 2:2:Sub\u00a0Two") {
		t.Fatal(got)
	}
	if len(*promoted) != 0 {
		t.Fatal("before the minute is out")
	}
	x.mu.Lock()
	x.look(gone.Add(refereeVoteAfter))
	x.mu.Unlock()
	if !slices.Equal(*promoted, []string{"s2"}) {
		t.Fatal(*promoted)
	}
	if got := s2.out.heard(); !slices.Contains(got, "referee") {
		t.Fatal(got)
	}
	if !x.hear(s2, kindOrder, 0, []byte("leave")) { // (its page goes on as the referee's: what the old link says is let be)
		t.Fatal("the chosen one's link ended for what it said")
	}
	if got := lastOf(a, "substituted"); got != "substituted Sub\u00a0Two" {
		t.Fatal(got)
	}
	if x.standing["s2"] != nil || x.standing["s1"] != s1 {
		t.Fatal("who stands by")
	}
	x.comes(refereeSeat, "none") // (the new referee's page)
	if x.host != refereeSeat {
		t.Fatal(x.host)
	}
	if got := lastOf(a, "substitutes"); got != "substitutes" {
		t.Fatal(got)
	}
}

// Most want to wait: nobody takes over, and the referee comes back.
func TestSubstituteWaitedFor(t *testing.T) {
	x, ref, a, b, c, promoted := refereed(t)
	x.standsBy("s1")
	x.leave(ref)
	gone := time.Now().Add(hostAway + time.Second)
	x.mu.Lock()
	x.look(gone)
	x.mu.Unlock()
	x.says(a, "substitute wait")
	x.says(b, "substitute wait")
	x.says(c, "substitute 1")
	x.mu.Lock()
	x.look(gone.Add(2 * refereeVoteAfter))
	x.mu.Unlock()
	if len(*promoted) != 0 {
		t.Fatal(*promoted)
	}
	x.comes(refereeSeat, "none")
	if x.host != refereeSeat || !x.refGone.IsZero() || x.subVotes != nil {
		t.Fatal(x.host, x.refGone, x.subVotes)
	}
}

// Nobody stands by: the players are told nothing new, and the game waits as before.
func TestSubstituteNobody(t *testing.T) {
	x, ref, a, _, _, _ := refereed(t)
	x.leave(ref)
	x.later(hostAway + time.Second)
	x.later(hostAway + time.Second + refereeVoteAfter)
	if got := a.out.heard(); !slices.Equal(got, []string{"waits"}) {
		t.Fatal(got)
	}
}

// One who stands by says nothing of the game; a vote for one who is not there counts for nothing.
func TestSubstituteHasNoSay(t *testing.T) {
	x, ref, a, _, _, _ := refereed(t)
	s := x.standsBy("s1")
	for _, said := range []string{"stand hosting 1", "stand playing", "substitute 1", "kick 100", "save 3 5", "vote 0", "signal 1 {}"} {
		if x.hear(s, kindOrder, 0, []byte(said)) {
			t.Fatal(said, "is taken")
		}
	}
	if x.hear(s, kindData, 0, []byte("abc")) {
		t.Fatal("game data")
	}
	x.leave(ref)
	x.later(hostAway + time.Second)
	x.says(a, "substitute 2") // (not here)
	if len(x.subVotes) != 0 {
		t.Fatal(x.subVotes)
	}
	x.says(a, "substitute 9")
	if x.hear(a, kindOrder, 0, []byte("substitute me")) {
		t.Fatal("taken")
	}
}

// The places: by the referee's rules, two at most, and never for who plays.
func TestSubstitutePlaces(t *testing.T) {
	a := &games{} // (the game is in no list: nothing is stored)
	g := &game{ID: "A", Maker: "m", Seats: make([]seat, 2), Settings: settings{Referee: true, Secret: true}}
	g.Seats[0].Owner = "p"
	g.Judge = "j"
	for _, c := range []struct {
		who  string
		fine bool
	}{{"p", false}, {"j", false}, {"s1", true}, {"s2", true}, {"s3", false}, {"s1", true}} {
		if err := a.substitutes(g, c.who, "N "+c.who); (err == nil) != c.fine {
			t.Fatal(c.who, err)
		}
	}
	if a.promote(g, "s1") { // (a hidden game's: not before who made it has accepted them)
		t.Fatal("not accepted")
	}
	if !a.acceptSub(g, "N s1") || !a.promote(g, "s1") || g.Judge != "s1" || !slices.Contains(g.Knew, "s1") || len(g.Subs) != 1 {
		t.Fatal(g.Judge, g.Knew, g.Subs)
	}
}

// Through the server's own ways: who may take a place, who accepts, and what the lobby shows.
func TestSubstituteWays(t *testing.T) {
	s, o, open := setUp(t)
	host, anna, bo, cy := open(), open(), open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	for i, p := range []browser{anna, bo, cy} {
		o.steam = "7656119000000001" + string(rune('0'+i))
		p.signsIn("steam", "/")
	}
	var id string
	json.Unmarshal([]byte(host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Secret":true`, 1), 200)), &id)
	at := "/api/v1/games/" + id
	host.wants(at+"/sit", `{"Seat":0,"Name":"H"}`, 200)
	host.wants(at+"/substitute/sit", `{"Name":"H"}`, 409) // (plays)
	anna.wants(at+"/substitute/sit", `{"Name":"Anna"}`, 200)
	bo.wants(at+"/substitute/sit", `{"Name":"Bo"}`, 200)
	cy.wants(at+"/substitute/sit", `{"Name":"Cy"}`, 409) // (two at most)
	anna.says("/api/v1/games", `"substitutes":[{"accepted":false,"here":false,"mine":true,"name":"Anna"},{"accepted":false,"here":false,"mine":false,"name":"Bo"}]`)
	bo.wants(at+"/substitute/accept", `{"Name":"Anna"}`, 403)
	host.wants(at+"/substitute/accept", `{"Name":"Anna"}`, 200)
	anna.wants(at+"/sit", `{"Seat":1,"Name":"Anna"}`, 409) // (accepted in a hidden game: may see all of it)
	cy.wants(at+"/substitute/stand", `{"Name":"Bo"}`, 403)
	host.wants(at+"/substitute/stand", `{"Name":"Bo"}`, 200) // (who made it frees the place)
	cy.wants(at+"/substitute/sit", `{"Name":"Cy"}`, 200)
	cy.wants(at+"/standby", `{}`, 403)   // (not accepted: the players could not choose them)
	anna.wants(at+"/standby", `{}`, 409) // (nobody plays)
	bo.wants(at+"/standby", `{}`, 403)   // (no place)
}

// A vote said before anybody stands by is no fault, and does not stop the room.
func TestSubstituteVoteBeforeAnyStandsBy(t *testing.T) {
	x, ref, a, _, _, _ := refereed(t)
	x.leave(ref)
	x.mu.Lock()
	x.look(time.Now().Add(hostAway + time.Second))
	x.mu.Unlock()
	x.says(a, "substitute wait")
	x.says(a, "substitute 1")
}

// Two who stand in line never have the same name: whoever made the game accepts and frees them by the name shown.
func TestSubstituteNamesDiffer(t *testing.T) {
	a := &games{}
	g := &game{ID: "S", Settings: settings{Referee: true}}
	if err := a.substitutes(g, "s1", "Cleo"); err != nil {
		t.Fatal(err)
	}
	if err := a.substitutes(g, "s2", "cleo"); err == nil {
		t.Fatal("the same name twice")
	}
	if err := a.substitutes(g, "s1", "Cleo"); err != nil { // (their own name again)
		t.Fatal(err)
	}
}
