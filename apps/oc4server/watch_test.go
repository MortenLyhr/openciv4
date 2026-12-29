package main

import (
	"context"
	"encoding/json"
	"fmt"
	"slices"
	"strings"
	"testing"

	"github.com/coder/websocket"
)

// (three play, seat 0 hosts and can show the game to watchers; watching allowed, direct links possible)
func watched(t *testing.T) (*table, *guest, *guest, *guest) {
	x, a, b, c := playing(t)
	x.game.Settings.Watch, x.game.Settings.Through, x.stun = true, false, "stun:x"
	x.says(a, "watchable 1")
	return x, a, b, c
}

func (x *table) watcher(account string) *guest {
	x.Helper()
	g := &guest{watcher: true, account: account, name: "Watcher " + account, out: newOutbox()}
	g.end = func() { x.ended[g] = true }
	if !x.join(g) {
		x.Fatal("not let in")
	}
	return g
}

// (what was heard, without the list of watchers)
func (x *table) heardBut(g *guest) []string {
	return slices.DeleteFunc(g.out.heard(), func(s string) bool { return strings.HasPrefix(s, "watchers") })
}

func TestWatcherIsLinkedDirectly(t *testing.T) {
	x, a, b, _ := watched(t)
	w := x.watcher("w")
	x.hears(a, "watchers 100:0:3:Watcher\u00a0w")
	x.hears(b, "watchers 100:0:3:Watcher\u00a0w")
	x.says(w, "stand none")
	x.says(w, "reach")
	x.hears(a, "3 1 watch 100 Watcher w", "direct 1 0 stun:x")
	x.hears(w, "3 1 ", "direct 1 1 stun:x")
	x.says(w, `signal 1 {"d":1}`)
	x.hears(a, `signal 1 {"d":1}`)
	x.says(a, `signal 1 {"d":2}`)
	x.hears(w, `signal 1 {"d":2}`)
	x.hear(a, kindSwitch, 1, nil)
	x.hears(w, "8 1 ")
	x.hear(w, kindSwitch, 1, nil)
	x.hears(a, "8 1 ")
	if x.watchers() != 1 || x.count() != 3 {
		t.Fatal(x.watchers(), x.count())
	}
}

// Nothing of the game goes through the server to or from a watcher, and a watcher has no say.
func TestWatcherHasNoSay(t *testing.T) {
	x, a, _, _ := watched(t)
	w := x.watcher("w")
	x.says(w, "reach")
	a.out.heard()
	w.out.heard()
	x.hear(a, kindData, 1, message(4, "a frame")) // (the host's game sends through the server: the channel ends)
	x.hears(w, "5 1 ")
	if got := x.heardBut(a); !slices.Equal(got, []string{"5 1 "}) {
		t.Fatal(got)
	}
	for _, said := range []string{"stand hosting 1", "stand playing", "vote 0", "give 1", "save 3 5", "check 3 1 abc", "status {}", "kick 100", "watchable 1", "begin 0"} {
		v := x.watcher("v" + said)
		if x.hear(v, kindOrder, 0, []byte(said)) {
			t.Fatal(said, "taken")
		}
		x.leaveWatcher(v) // (room for the next: more than a game takes are told it is full, and not listened to)
	}
	for _, kind := range []byte{kindData, kindOpened, 9} {
		v := x.watcher(fmt.Sprint("k", kind))
		if x.hear(v, kind, 0, message(3, "an order")) {
			t.Fatal(kind, "taken")
		}
		x.leaveWatcher(v)
	}
	if x.host != 0 || x.count() != 3 || x.game.status != nil || x.save != nil {
		t.Fatal("the game changed", x.host, x.count())
	}
}

func TestWatchersNeverHost(t *testing.T) {
	x, a, b, c := watched(t)
	w := x.watcher("w")
	x.leave(a)
	x.leave(b)
	x.leave(c)
	if x.host == w.seat || len(x.here) != 0 {
		t.Fatal(x.host)
	}
	if got := x.heardBut(w); !slices.Contains(got, "unwatchable "+notPlayed) {
		t.Fatal(got)
	}
	if x.watchers() != 0 {
		t.Fatal("still watching")
	}
}

func TestWhyNotWatching(t *testing.T) {
	x, a, _, _ := watched(t)
	x.game.Settings.Watch = false
	x.hears(x.watcher("w"), "unwatchable "+notWatchable)
	x.game.Settings.Watch, x.game.Settings.Secret, x.game.Settings.Referee = true, true, true
	x.hears(x.watcher("w"), "unwatchable "+notHidden)
	x.game.Settings.Secret, x.game.Settings.Referee, x.game.Settings.Through = false, false, true
	x.hears(x.watcher("w"), "unwatchable "+notThrough)
	x.game.Settings.Through = false
	x.says(a, "watchable 0") // (the host's game can't)
	w := x.watcher("w")
	x.says(w, "reach")
	x.hears(w, "unwatchable "+notByHost)
	x.says(a, "watchable 1")
	x.hears(w, "watch again")
	x.says(w, "reach")
	w.out.heard()
	x.says(a, "indirect 1") // (no direct link)
	x.hears(w, "5 1 ", "unwatchable "+notDirect)
	x.says(w, "reach")
	w.out.heard()
	x.says(w, "indirect 2")
	x.hears(w, "5 2 ", "unwatchable "+notDirect)
}

func TestWatchersAtMost(t *testing.T) {
	x, _, _, _ := watched(t)
	for i := range watchersMost {
		x.watcher(fmt.Sprint(i))
	}
	late := x.watcher("one too many")
	x.hears(late, "unwatchable "+notRoom)
	if !x.hear(late, kindOrder, 0, []byte("stand none")) { // (its link stays until it has heard why)
		t.Fatal("the link of one told the game is full ended at once")
	}
	x.watcher("0") // (the same account again: takes over)
	if x.watchers() != watchersMost {
		t.Fatal(x.watchers())
	}
}

func TestWatcherVotedAway(t *testing.T) {
	x, a, b, c := watched(t)
	w := x.watcher("w")
	x.says(w, "reach")
	for _, g := range []*guest{a, b, c, w} {
		g.out.heard()
	}
	x.says(b, "kick 100")
	x.hears(c, "watchers 100:1:3:Watcher\u00a0w")
	x.says(b, "kick 100") // (once each)
	x.says(c, "kick 100")
	if got := x.heardBut(w); !slices.Equal(got, []string{"5 1 ", "unwatchable " + sentAway}) || !x.ended[w] {
		t.Fatal(got)
	}
	x.hears(a, "watchers 100:1:3:Watcher\u00a0w", "5 1 ", "watchers")
	x.hears(x.watcher("w"), "unwatchable "+sentAway)
	x.watcher("another")
}

// A new host: the watchers' links to the one before end, and they ask again once the new one's game is up.
func TestWatchersAndAnotherHost(t *testing.T) {
	x, a, b, _ := watched(t)
	w := x.watcher("w")
	x.says(w, "reach")
	w.out.heard()
	x.says(a, "give 1")
	if got := x.heardBut(w); !slices.Equal(got, []string{"5 1 ", "watch again", "role 100 1 2"}) && !slices.Equal(got, []string{"5 1 ", "watch again"}) {
		t.Fatal(got)
	}
	x.says(b, "stand hosting 2")
	if got := x.heardBut(w); !slices.Contains(got, "watch again") {
		t.Fatal(got)
	}
	x.says(w, "reach")
	x.hears(w, "unwatchable "+notByHost) // (the new host has not said that its game can)
}

// The door: who plays can't watch, a game can only be watched when its maker allowed it, and a page that knows nothing of
// watchers makes games as before.
func TestWatchDoor(t *testing.T) {
	s, o, open := setUp(t)
	host, anna := open(), open()
	host.setsUp(s)
	host.signsIn("steam", "/")
	o.steam = "76561190000000002"
	anna.signsIn("steam", "/")
	host.says("/api/v1/me", `"watch":true`)
	// (what a link to watch is told before it ends: a browser can't read why a link was not made)
	told := func(b browser, game string) string {
		t.Helper()
		c, _, err := websocket.Dial(context.Background(), strings.Replace(b.at, "http", "ws", 1)+"/api/v1/watch/"+game, &websocket.DialOptions{HTTPClient: b.Client, Subprotocols: []string{keyWord}})
		if err != nil {
			t.Fatal(err)
		}
		defer c.CloseNow()
		_, m, err := c.Read(context.Background())
		if err != nil || len(m) < 9 {
			t.Fatal(m, err)
		}
		if _, _, err := c.Read(context.Background()); err == nil {
			t.Fatal("the link stays")
		}
		return string(m[9:])
	}
	var id, old, hidden string
	json.Unmarshal([]byte(host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Watch":true`, 1), 200)), &id)
	json.Unmarshal([]byte(host.wants("/api/v1/games", aGame, 200)), &old)
	json.Unmarshal([]byte(host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Watch":true,"Secret":true`, 1), 200)), &hidden)
	if !s.games.get(id).Settings.Watch || s.games.get(old).Settings.Watch || s.games.get(hidden).Settings.Watch {
		t.Fatal("watching where it was not asked for")
	}
	host.wants("/api/v1/games/"+id+"/sit", `{"Seat":0,"Name":"H"}`, 200)
	if got := told(host, id); got != "unwatchable "+notPlayer { // (plays in it)
		t.Fatal(got)
	}
	host.wants("/api/v1/games/"+id+"/watch", `{}`, 403)
	anna.wants("/api/v1/games/"+old+"/watch", `{}`, 403)
	if got := told(anna, old); got != "unwatchable "+notWatchable {
		t.Fatal(got)
	}
	anna.wants("/api/v1/games/"+id+"/watch", `{}`, 403) // (nobody plays it now: the lobby is told)
	if got := told(anna, id); got != "unwatchable "+notPlayed {
		t.Fatal(got)
	}
	var locked string
	json.Unmarshal([]byte(host.wants("/api/v1/games", strings.Replace(aGame, `"Name":"a"`, `"Name":"a","Watch":true,"Password":"tundra"`, 1), 200)), &locked)
	if got := told(anna, locked); got != "unwatchable "+notEntered {
		t.Fatal(got)
	}
	anna.wants("/api/v1/games/"+locked+"/watch", `{"Password":"tundra"}`, 403) // (let in; nobody plays it)
	if got := told(anna, locked); got != "unwatchable "+notPlayed {
		t.Fatal(got)
	}
	if got := told(anna, "NOTHERE000"); got != "unwatchable "+notThere {
		t.Fatal(got)
	}
	if got := told(anna, id+"?edition=7"); got != "unwatchable "+notPlayed { // (nobody plays: said before the edition)
		t.Fatal(got)
	}
	anna.says("/api/v1/games", `"Watch":true`)
	anna.says("/api/v1/games", `"watching":0`)
}

// A host who chose no direct links has no watchers: they are told why, and nothing is offered.
func TestWatchersOfAHostWithoutDirectLinks(t *testing.T) {
	x, a, _, _ := watched(t)
	a.direct = "0"
	w := x.watcher("w")
	x.says(w, "reach")
	x.hears(w, "unwatchable "+notByHost)
	if got := x.heardBut(a); len(got) != 0 {
		t.Fatal(got)
	}
}

// A player whose page comes again hears who watches, and how the votes stand.
func TestWatchersToldToOneWhoComesAgain(t *testing.T) {
	x, _, b, _ := watched(t)
	x.watcher("w")
	x.says(b, "kick 100")
	b2 := x.comes(b.seat, "playing")
	if got := b2.out.heard(); !slices.Contains(got, "watchers 100:1:3:Watcher\u00a0w") {
		t.Fatal(got)
	}
}

// The lobby is told beforehand how likely watching whoever hosts is, by what the host's page found of itself.
func TestWatchChance(t *testing.T) {
	x, a, _, _ := watched(t)
	for _, c := range []struct{ able, direct, want string }{{"", "1", ""}, {"2", "1", "likely"}, {"0", "1", "unlikely"}, {"1", "1", "unlikely"}, {"2", "0", "no"}} {
		a.able, a.direct = c.able, c.direct
		x.later(0)
		if got := watchChanceOf(x.room); got != c.want {
			t.Fatal(c, got)
		}
	}
	x.says(a, "watchable 0")
	x.later(0)
	if got := watchChanceOf(x.room); got != "no" {
		t.Fatal(got)
	}
}

// No player sees the whole map: who has watched a game since it began takes no seat in it, and who has had a seat watches it no more.
func TestWatchedNoSeat(t *testing.T) {
	a := &games{}
	g := &game{ID: "W", Started: true, Seats: make([]seat, 3), Settings: settings{Watch: true}}
	a.watches(g, "w")
	if err := a.sit(g, "w", 1, "Watcher", "", ""); err == nil {
		t.Fatal("one who watched took a seat")
	}
	if err := a.sit(g, "p", 1, "Player", "", ""); err != nil {
		t.Fatal(err)
	}
	if !a.hasSeated(g, "p") || a.hasSeated(g, "w") {
		t.Fatal("who has had a seat")
	}
	g.Seats[1] = seat{} // (stood up: still had one)
	if !a.hasSeated(g, "p") {
		t.Fatal("forgot")
	}
	x, _, _, _ := watched(t) // (one who joins as a watcher is written down)
	seen := []string{}
	x.onWatch = func(account string) { seen = append(seen, account) }
	x.watcher("v")
	if !slices.Equal(seen, []string{"v"}) {
		t.Fatal(seen)
	}
}

// A blocked account's links without a seat end too.
func TestCutWatcher(t *testing.T) {
	x, _, _, _ := watched(t)
	x.game.room = x.room
	w, v := x.watcher("w"), x.watcher("v")
	s := &guest{standby: true, account: "w", out: newOutbox()}
	s.end = func() { x.ended[s] = true }
	x.standing = map[string]*guest{"w": s}
	a := &games{all: []*game{x.game}}
	a.cut("w")
	if !x.ended[w] || x.ended[v] || !x.ended[s] || x.watchers() != 1 {
		t.Fatal(x.ended[w], x.ended[v], x.ended[s], x.watchers())
	}
}
