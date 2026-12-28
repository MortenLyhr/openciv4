package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"os"
	"slices"
	"strings"
	"testing"
	"time"
)

// (what a player's page would hear: orders as text, pieces as "kind channel data")
func (o *outbox) heard() []string {
	o.mu.Lock()
	defer o.mu.Unlock()
	all := []string{}
	for _, p := range o.waiting {
		b := p.b
		if text := string(b[9:]); b[0] == kindOrder {
			all = append(all, text)
		} else {
			all = append(all, fmt.Sprintf("%d %d %s", b[0], binary.LittleEndian.Uint32(b[1:]), text))
		}
	}
	for _, p := range o.waiting {
		o.count(p, -1)
	}
	o.waiting = nil
	return all
}

type table struct {
	*testing.T
	*room
	ended   map[*guest]bool
	save    []byte
	turn    int
	dropped []int
}

func sitDown(t *testing.T, seats int) *table {
	r := newRoom(&game{ID: "A", Seats: make([]seat, seats), Settings: settings{Through: true}})
	x := &table{T: t, room: r, ended: map[*guest]bool{}}
	r.made = func() (string, []byte) { return "--map\nTerra", x.save }
	r.keep = func(turn int, b []byte) error { x.save, x.turn = b, turn; return nil }
	r.drop = func(turn int) { x.dropped = append(x.dropped, turn) }
	return x
}

func (x *table) comes(seat int, stands string) *guest {
	x.Helper()
	g := &guest{seat: seat, name: fmt.Sprint("p", seat), out: newOutbox()}
	g.end = func() { x.ended[g] = true }
	if !x.join(g) {
		x.Fatal("not let in")
	}
	x.says(g, "stand "+stands)
	return g
}

func (x *table) says(g *guest, line string) {
	x.Helper()
	if !x.hear(g, kindOrder, 0, []byte(line)) {
		x.Fatal(line, "is not taken")
	}
}

func (x *table) hears(g *guest, want ...string) {
	x.Helper()
	if got := g.out.heard(); !slices.Equal(got, want) {
		x.Fatalf("seat %d heard %q, not %q", g.seat, got, want)
	}
}

func (x *table) later(d time.Duration) {
	x.mu.Lock()
	defer x.mu.Unlock()
	x.look(time.Now().Add(d))
}

func message(kind byte, text string) []byte {
	b := binary.LittleEndian.AppendUint32(nil, uint32(1+len(text)))
	return append(append(b, kind), text...)
}

// (three play, seat 0 hosts)
func playing(t *testing.T) (*table, *guest, *guest, *guest) {
	x := sitDown(t, 3)
	a, b, c := x.comes(0, "none"), x.comes(1, "none"), x.comes(2, "none")
	x.says(a, "stand hosting 1")
	x.says(b, "stand playing")
	x.says(c, "stand playing")
	for _, g := range []*guest{a, b, c} {
		g.out.heard()
	}
	return x, a, b, c
}

func TestHosting(t *testing.T) {
	x := sitDown(t, 3)
	b := x.comes(1, "none") // (the first who comes hosts, and begins a new game)
	x.hears(b, "begin 0\n--map\nTerra", "role 1 1 1")
	a := x.comes(0, "none")
	x.hears(a, "role 0 1 1")
	x.says(a, "reach") // (waits: the game is not up)
	x.hears(b)
	x.says(b, "stand hosting 1")
	x.hears(b, "3 1 0 p0")
	x.hears(a, "3 1 ")
	// what they say to each other
	x.hear(a, kindData, 1, message(1, "hello"))
	x.hears(b, "4 1 "+string(message(1, "hello")))
	x.hear(b, kindData, 1, []byte("anything"))
	x.hears(a, "4 1 anything")
	// saves, and how the game stands: only the host's
	x.says(b, "save 7 5")
	x.hear(b, kindData, 0, []byte("abc"))
	x.hear(b, kindData, 0, []byte("de"))
	x.says(a, "save 7 3")
	x.hear(a, kindData, 0, []byte("bad"))
	x.says(b, `status {"turn":7}`)
	x.says(a, `status {"turn":9}`)
	if string(x.save) != "abcde" || x.turn != 7 || x.game.status.Turn != 7 {
		t.Fatal(string(x.save), x.game.status)
	}
	// a player who says what is not the game's
	if x.hear(a, kindData, 1, []byte("GET / HTTP/1.1")) || x.hear(a, kindOrder, 0, []byte("begin 0")) || x.hear(a, kindOpened, 1, nil) || x.hear(a, kindOrder, 0, fmt.Appendf(nil, "save 1 %d", turnMost+1)) {
		t.Fatal("taken")
	}
	// the page of a player opened again
	before := a
	a = x.comes(0, "none")
	if !x.ended[before] {
		t.Fatal("two links for a seat")
	}
	x.hears(b, "5 1 ")
	x.hears(a, "role 0 1 1")
	x.leave(before) // (its link ends only now: nothing happens to the new one)
	if x.here[0] != a {
		t.Fatal("gone with the one before")
	}
	// everybody leaves; who comes first goes on from the save
	x.leave(b)
	x.leave(a)
	x.later(time.Hour)
	c := x.comes(2, "none")
	x.later(time.Hour)
	x.hears(c, "role 2 1 1", "begin 5\n--map\nTerra", "4 0 abcde", "role 2 2 2")
}

func TestHostBlinks(t *testing.T) {
	x, a, b, _ := playing(t)
	x.says(b, "reach")
	a.out.heard()
	x.leave(a)
	x.later(0)
	x.hears(b, "3 1 ", "5 1 ")
	x.says(b, "reach")
	a = x.comes(0, "hosting 1")
	x.hears(a, "role 0 0 1", "3 1 1 p1")
	x.hears(b, "3 2 ")
	// (the page loaded again: its game is gone, the others go on at once)
	x.leave(a)
	a = x.comes(0, "none")
	if x.votes == nil || x.host != -1 {
		t.Fatal("no vote")
	}
}

func TestHostLost(t *testing.T) {
	x, a, b, c := playing(t)
	x.leave(a)
	x.later(6 * time.Second)
	if got := b.out.heard(); len(got) != 1 || !strings.HasPrefix(got[0], "vote ") || !strings.HasSuffix(got[0], " 1:0 2:0 mine:-1") {
		t.Fatal(got)
	}
	// the one before comes back meanwhile: a player, no host
	a = x.comes(0, "hosting 1")
	if a.stands != "playing" || x.host != -1 {
		t.Fatal(a.stands, x.host)
	}
	c.out.heard()
	x.says(b, "vote 2")
	x.says(c, "vote 2")
	if x.host != 2 || x.hosting != 2 || x.votes != nil {
		t.Fatal(x.host, x.hosting)
	}
	if got := c.out.heard(); got[len(got)-1] != "role 2 2 2" {
		t.Fatal(got) // (it has the game: nothing to begin from)
	}
	x.says(b, "reach")
	x.says(c, "stand hosting 1") // (not its number)
	if x.up {
		t.Fatal("an old host is taken")
	}
	x.says(c, "stand hosting 2")
	if got := b.out.heard(); got[len(got)-1] != "3 1 " {
		t.Fatal(got)
	}
}

func TestNobodyVotes(t *testing.T) {
	x, a, b, c := playing(t)
	b.ping, c.ping = 80*time.Millisecond, 20*time.Millisecond
	x.leave(a)
	x.later(6 * time.Second)
	x.later(30 * time.Second)
	if x.host != -1 {
		t.Fatal("too soon")
	}
	x.later(70 * time.Second)
	if x.host != 2 {
		t.Fatal("not the best line:", x.host)
	}
	// it does not get the game up
	x.later(hostLoad + 2*time.Minute)
	if x.host != 1 {
		t.Fatal("still waited for:", x.host)
	}
	// only one is left: no vote
	x, a, b, c = playing(t)
	x.leave(a)
	x.leave(c)
	x.later(6 * time.Second)
	if x.host != 1 {
		t.Fatal(x.host)
	}
	_ = b
}

func TestGiven(t *testing.T) {
	x, a, b, c := playing(t)
	x.says(b, "give 2") // (only the host may)
	if x.host != 0 {
		t.Fatal("given by a player")
	}
	x.says(b, "reach")
	a.out.heard()
	b.out.heard()
	x.hear(a, kindData, 1, []byte("go to 2"))
	x.says(a, "give 2")
	x.hears(b, "4 1 go to 2", "5 1 ", "role 1 2 2")
	x.hears(c, "role 2 2 2")
	x.vacant(2)
	if !x.ended[c] || x.votes == nil {
		t.Fatal("still there")
	}
}

func TestSlow(t *testing.T) {
	o := newOutbox()
	for range waitsMost/pieceMost + 1 {
		o.put(kindData, 1, make([]byte, pieceMost))
	}
	if !o.ended || o.take() != nil {
		t.Fatal("no end")
	}
	o = newOutbox()
	o.put(kindOrder, 0, []byte("end"))
	o.last()
	o.put(kindOrder, 0, []byte("more"))
	if b := o.take(); !bytes.HasSuffix(b, []byte("end")) || o.take() != nil {
		t.Fatal(b)
	}
}

func TestGamesAtOnce(t *testing.T) {
	s, _, _ := setUp(t)
	a := s.games
	a.most, a.limits = 2, func(string) (int, int) { return 0, 1 }
	add := func(id, maker string) *game {
		g := &game{ID: id, Maker: maker, Seats: make([]seat, 2)}
		a.all = append(a.all, g)
		return g
	}
	open := func(g *game) string {
		r, err := a.open(g, 0)
		if err != nil {
			return err.Error()
		}
		out := newOutbox()
		r.join(&guest{seat: 0, out: out, end: func() {}})
		return ""
	}
	mine, other := add("A", "me"), add("B", "me")
	if open(mine) != "" || open(mine) != "" || !strings.Contains(open(other), "Another game") {
		t.Fatal("limits")
	}
	if open(add("C", "x")) != "" || !strings.Contains(open(add("D", "y")), "2 games") {
		t.Fatal("limits")
	}
	r := mine.playing()
	r.leave(r.here[0])
	if err := open(other); err != "" {
		t.Fatal(err)
	}
	if err := a.keepSave(other, 3, []byte("save")); err != nil {
		t.Fatal(err)
	}
	other.Seats[1] = seat{Owner: "x", Name: "Bo B"}
	if settings, save := a.beginning(other); string(save) != "save" || !strings.Contains(settings, "--seat-name\n1=Bo B\n--vacant\n0") {
		t.Fatal(settings, save)
	}
	os.RemoveAll(a.folder(other))
	if settings, save := a.beginning(other); save != nil || !strings.Contains(settings, "\n--slot\n1=human::") || strings.Contains(settings, "--era") || strings.Contains(settings, "--option") {
		t.Fatal(settings)
	}
	other.Settings.Era, other.Settings.Victories, other.Settings.StartPoints = "ERA_MEDIEVAL", []string{"VICTORY_TIME", "VICTORY_SCORE"}, 700
	other.Settings.Options, other.Settings.MapOptions = map[string]bool{"GAMEOPTION_B": false, "GAMEOPTION_A": true}, map[int]int{1: 0, 0: 2}
	if settings, _ := a.beginning(other); !other.Settings.restFits() || !strings.Contains(settings, "\n--era\nERA_MEDIEVAL\n--option\nGAMEOPTION_A=1\n--option\nGAMEOPTION_B=0\n"+
		"--victories\nVICTORY_TIME,VICTORY_SCORE\n--map-option\n0=2\n--map-option\n1=0\n--advanced-start-points\n700\n") {
		t.Fatal(settings)
	}
	for name, s := range map[string]settings{"era": {Era: "ERA_A\n--save"}, "another kind": {Era: "VICTORY_TIME"}, "option": {Options: map[string]bool{"GAMEOPTION_A=1\n--save": true}},
		"victory": {Victories: []string{"VICTORY_A,B"}}, "map option": {MapOptions: map[int]int{-1: 0}}, "points": {StartPoints: -1}} {
		if s.restFits() {
			t.Error(name)
		}
	}
	a.remove(other)
	if other.playing() != nil {
		t.Fatal("still played")
	}
}

func TestChecks(t *testing.T) {
	x, a, b, c := playing(t)
	x.says(a, "check 4 100 aa")
	x.says(b, "check 4 100 aa")
	x.says(b, "check 5 150 cc")
	x.says(a, "check 5 151 dd") // (another moment)
	x.says(c, "check 4 100 bb") // (a player's is another: the host's save is good)
	if len(x.dropped) != 0 {
		t.Fatal(x.dropped)
	}
	x.says(a, "check 6 200 aa")
	x.says(b, "check 6 200 bb") // (one against one: nobody knows)
	if len(x.dropped) != 0 {
		t.Fatal(x.dropped)
	}
	x.says(c, "check 6 200 bb")
	if !slices.Equal(x.dropped, []int{6}) {
		t.Fatal(x.dropped)
	}
	if x.hear(a, kindOrder, 0, []byte("check 6 200")) || x.hear(a, kindOrder, 0, []byte("check x 200 aa")) {
		t.Fatal("taken")
	}
}

func TestLeaves(t *testing.T) {
	x, a, b, _ := playing(t)
	x.says(a, "leave")
	if !x.ended[a] || x.votes == nil { // (nobody waits for a host who has said so)
		t.Fatal("waited for")
	}
	x.says(b, "leave")
	if x.host != 2 {
		t.Fatal(x.host)
	}
}

func TestTurnsKept(t *testing.T) {
	s, _, _ := setUp(t)
	a, g := s.games, &game{ID: "ABCDEFGHIJ", Seats: make([]seat, 2)}
	now := func() string { b, _ := os.ReadFile(a.saved(g)); return string(b) }
	for turn := 90; turn <= 105; turn++ {
		if err := a.keepSave(g, turn, fmt.Append(nil, turn)); err != nil {
			t.Fatal(err)
		}
	}
	if all := a.turnSaves(g); len(all) != turnsKept || all[0] != 96 || now() != "105" {
		t.Fatal(all, now())
	}
	a.dropSave(g, 105)
	if now() != "104" {
		t.Fatal(now())
	}
	a.keepSave(g, 100, []byte("anew"))
	if all := a.turnSaves(g); all[len(all)-1] != 100 || now() != "anew" {
		t.Fatal(all, now())
	}
}

func TestDirect(t *testing.T) {
	x := sitDown(t, 2)
	x.stun, x.game.Settings.Through = "stun:x", false
	a, b := x.comes(0, "none"), x.comes(1, "none")
	x.says(a, "stand hosting 1")
	x.says(b, "reach")
	a.out.heard()
	x.hears(b, "role 1 0 1", "3 1 ", "direct 1 1 stun:x")
	x.says(b, `signal 1 {"d":1}`)
	x.hears(a, `signal 1 {"d":1}`)
	x.hear(a, kindSwitch, 1, nil)
	x.hears(b, "8 1 ")
	x.says(a, "indirect 1")
	x.hear(a, kindClosed, 1, nil)
	x.says(b, "indirect 1") // (both pages say it: once)
	x.says(b, "reach")
	x.hears(b, "5 1 ", "3 2 ", "direct 2 1 stun:x") // (once more)
	a.out.heard()
	if x.hear(b, kindOrder, 0, []byte("signal 2 "+strings.Repeat("a", 17<<10))) {
		t.Fatal("too much")
	}
	x.says(b, "indirect 2")
	x.hear(b, kindClosed, 2, nil)
	x.says(b, "reach")
	x.hears(b, "5 2 ", "3 3 ") // (twice in vain: through the server from now on)
	x.says(b, `signal 3 {"d":1}`)
	x.hears(a, "5 2 ", "3 3 1 p1") // (and no words of a way that nobody was told to look for)
}

// Each player's own choice: a way is looked for only between two who both said yes, and nothing about one reaches or leaves a page
// whose player said no.
func TestDirectChoice(t *testing.T) {
	for _, c := range []struct {
		host, player string // ("": a page before 0.11.0)
		through      bool
		direct       bool
		how          string
	}{
		{"1", "1", false, true, "t"}, {"", "", false, true, "t"}, {"", "1", false, true, "t"}, {"1", "", false, true, "t"},
		{"0", "1", false, false, "h"}, {"1", "0", false, false, "o"}, {"0", "0", false, false, "o"}, {"", "0", false, false, "o"}, {"0", "", false, false, "h"},
		{"1", "1", true, false, "g"}, {"", "", true, false, "g"},
	} {
		x := sitDown(t, 2)
		x.stun, x.game.Settings.Through = "stun:x", c.through
		a, b := x.comes(0, "none"), x.comes(1, "none")
		a.direct, b.direct = c.host, c.player
		x.says(a, "stand hosting 1")
		x.says(b, "reach")
		x.look(time.Now())
		heard := strings.Join(append(a.out.heard(), b.out.heard()...), "\n")
		if strings.Contains(heard, "direct ") != c.direct {
			t.Fatalf("%+v: %q", c, heard)
		}
		x.says(b, `signal 1 {"c":"203.0.113.7"}`)
		x.says(a, `signal 1 {"c":"198.51.100.9"}`)
		x.hear(a, kindSwitch, 1, nil)
		told := strings.Join(append(a.out.heard(), b.out.heard()...), "\n")
		if strings.Contains(told, "signal") != c.direct || strings.Contains(told, "8 1 ") != c.direct {
			t.Fatalf("%+v: %q", c, told)
		}
		if how := x.how(a, b); c.direct && how != "d" || !c.direct && how != c.how {
			t.Fatalf("%+v: %s", c, how)
		}
		if strings.Contains(heard+told+x.said, "203.0.113") != c.direct || strings.Contains(x.said, "203.0.113") {
			t.Fatalf("%+v: an address", c)
		}
	}
}

// The referee: its page may link like a player's, its program never, and nobody hears of a try.
func TestDirectReferee(t *testing.T) {
	for _, page := range []bool{true, false} {
		x := sitDown(t, 2)
		x.stun, x.game.Settings.Through, x.game.Settings.Referee = "stun:x", false, true
		r, b := x.comes(refereeSeat, "none"), x.comes(0, "none")
		b.direct = "1"
		if page {
			r.direct = "1"
		}
		x.says(r, "stand hosting 1")
		x.says(b, "reach")
		x.look(time.Now())
		if heard := strings.Join(b.out.heard(), " "); strings.Contains(heard, "direct ") != page || !strings.Contains(heard, map[bool]string{true: "0:t:", false: "0:p:"}[page]) {
			t.Fatal(page, heard)
		}
		x.upAt = time.Now().Add(-time.Hour)
		x.says(b, "stand playing")
		x.says(b, "able 2")
		x.look(time.Now())
		if heard := strings.Join(b.out.heard(), " "); strings.Contains(heard, "suggest") {
			t.Fatal(heard)
		}
	}
}

// The choice changed in the game: yes is tried on the link that is there.
func TestDirectChanged(t *testing.T) {
	x := sitDown(t, 2)
	x.stun, x.game.Settings.Through = "stun:x", false
	a, b := x.comes(0, "none"), x.comes(1, "none")
	a.direct, b.direct = "1", "0"
	x.says(a, "stand hosting 1")
	x.says(b, "reach")
	a.out.heard()
	x.hears(b, "role 1 0 1", "links 0:H1:0:- 1:o:0:-", "3 1 ")
	x.says(b, "direct 1")
	x.hears(b, "direct 1 1 stun:x", "links 0:H1:0:- 1:t:0:-")
	x.hear(b, kindSwitch, 1, nil)
	x.says(b, "direct 0")
	x.says(b, "indirect 1")
	x.hear(b, kindClosed, 1, nil)
	x.says(b, "reach")
	x.says(b, "direct 1") // (what failed before the choice is tried anew)
	b.out.heard()
	if x.fails[[2]int{0, 1}] != 0 || x.how(a, b) != "t" {
		t.Fatal(x.fails, x.how(a, b))
	}
	if x.hear(b, kindOrder, 0, []byte("direct yes")) || x.hear(b, kindOrder, 0, []byte("able 9")) {
		t.Fatal("taken")
	}
}

// Another host is suggested: the user's example. A and B have direct links on, C has them on but is blocked, D has them off.
func TestSuggest(t *testing.T) {
	sit := func(host int, referee bool) (*table, []*guest) {
		x := sitDown(t, 4)
		x.stun, x.game.Settings.Through, x.game.Settings.Referee = "stun:x", false, referee
		all := []*guest{}
		for seat, c := range []struct{ direct, able string }{{"1", "2"}, {"1", "2"}, {"1", "0"}, {"0", ""}} {
			g := &guest{seat: seat, name: fmt.Sprint("p", seat), out: newOutbox(), direct: c.direct, end: func() {}}
			x.join(g)
			x.says(g, "stand none")
			if c.able != "" {
				x.says(g, "able "+c.able)
			}
			all = append(all, g)
		}
		if !referee {
			x.host = host
			x.hosting = 1
			x.says(all[host], "stand hosting 1")
		}
		for seat, g := range all {
			if seat != host && !referee {
				x.says(g, "stand playing")
				x.says(g, "reach")
			}
		}
		return x, all
	}
	asked := func(x *table, all []*guest) string {
		x.look(time.Now())
		out := ""
		for _, g := range all {
			for _, line := range g.out.heard() {
				if strings.HasPrefix(line, "suggest") {
					out += fmt.Sprintf("%d: %s; ", g.seat, line)
				}
			}
		}
		return out
	}
	fail := func(x *table, host *guest) { // (what was tried with this host did not come about)
		for n, p := range host.channels {
			if p.tried && !p.direct {
				x.says(host, fmt.Sprint("indirect ", n))
			}
		}
	}
	// A hosts: B is linked directly, C and D are not. Nobody is asked.
	x, all := sit(0, false)
	for n, p := range all[0].channels {
		if p.player == all[1] {
			x.hear(all[0], kindSwitch, n, nil)
		}
	}
	fail(x, all[0])
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); got != "" {
		t.Fatal(got)
	}
	if how := x.how(all[0], all[1]) + x.how(all[0], all[2]) + x.how(all[0], all[3]); how != "dbo" {
		t.Fatal(how)
	}
	// C hosts, whose page finds no way out: A and B could link, and are asked once, with everybody else.
	x, all = sit(2, false)
	if got := asked(x, all); got != "" {
		t.Fatal("before the tries are over: ", got)
	}
	fail(x, all[2])
	if got := asked(x, all); got != "" {
		t.Fatal("too early: ", got)
	}
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); got != "0: suggest 0 0,1; 1: suggest 0 0,1; 2: suggest 0 0,1; 3: suggest 0 0,1; " {
		t.Fatal(got)
	}
	if got := asked(x, all); got != "" {
		t.Fatal("twice: ", got)
	}
	// D hosts, who has it off: the same, and the one with the better line to the server is named.
	x, all = sit(3, false)
	all[0].ping, all[1].ping = 80*time.Millisecond, 20*time.Millisecond
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); !strings.HasPrefix(got, "0: suggest 1 0,1; ") {
		t.Fatal(got)
	}
	// ... but nobody whose own line is worse than the host's.
	x, all = sit(3, false)
	all[0].ping, all[1].ping = 80*time.Millisecond, 90*time.Millisecond
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); got != "" {
		t.Fatal(got)
	}
	// B hosts: A is linked. Nobody is asked. Then only one other could: nobody is asked either.
	x, all = sit(1, false)
	for n := range all[1].channels {
		x.hear(all[1], kindSwitch, n, nil)
	}
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); got != "" {
		t.Fatal(got)
	}
	x, all = sit(3, false)
	x.says(all[1], "direct 0")
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); got != "" {
		t.Fatal(got)
	}
	// Where only a referee may host, never.
	x, all = sit(0, true)
	x.upAt = time.Now().Add(-time.Minute)
	if got := asked(x, all); got != "" {
		t.Fatal(got)
	}
}

func TestReferee(t *testing.T) {
	x, a, b, c := playing(t)
	r := x.comes(refereeSeat, "none")
	if x.host != 0 {
		t.Fatal("not before a turn ends")
	}
	x.says(a, "save 3 5")
	x.hear(a, kindData, 0, []byte("abcde"))
	x.hears(r, "role 99 0 1", "begin 5\n--map\nTerra", "4 0 abcde", "role 99 99 2")
	x.says(r, "stand hosting 2")
	for _, g := range []*guest{a, b, c} {
		x.says(g, "stand playing")
	}
	x.leave(r)
	x.later(hostAway + time.Second)
	if x.host >= 0 || x.votes == nil {
		t.Fatal("no vote")
	}
	x.comes(refereeSeat, "none") // (while they vote: a player has the game on, and hands it over)
	if x.host < 0 || x.host == refereeSeat || x.votes != nil {
		t.Fatal(x.host, x.votes)
	}
	if x.count() != 3 {
		t.Fatal(x.count())
	}
}

func TestOnlyReferee(t *testing.T) {
	x := sitDown(t, 2)
	x.game.Settings.Referee = true
	a := x.comes(0, "none")
	x.later(time.Hour)
	if x.host != -1 {
		t.Fatal("a player hosts")
	}
	r := x.comes(refereeSeat, "none")
	x.says(r, "stand hosting 1")
	x.says(a, "stand playing")
	a.out.heard()
	x.leave(r)
	x.later(hostAway + time.Second)
	x.later(hostAway + 2*time.Second)
	x.hears(a, "waits")
	x.comes(refereeSeat, "none")
	if x.host != refereeSeat {
		t.Fatal(x.host)
	}
}

func TestServerAgain(t *testing.T) { // (started again while a game is played: who hosted hosts on)
	x := sitDown(t, 3)
	b := x.comes(1, "playing")
	if x.host != -1 {
		t.Fatal("another hosts")
	}
	x.comes(0, "hosting 7")
	if x.host != 0 || !x.up || x.hosting != 7 {
		t.Fatal(x.host, x.up, x.hosting)
	}
	x.says(b, "stand hosting 9")
	if x.host != 0 || x.hosting != 7 {
		t.Fatal("taken from who hosts")
	}
	y := sitDown(t, 3) // (the host does not come back: every page gets the time to find the server again first)
	y.comes(2, "playing")
	y.later(hostAway + time.Second)
	if y.host != -1 {
		t.Fatal("too early: ", y.host)
	}
	y.later(hostBack + time.Second)
	if y.host != 2 {
		t.Fatal(y.host)
	}
}

func TestHandedOver(t *testing.T) { // (the server before this one wrote down who hosted: handover.go)
	x := sitDown(t, 3)
	x.host, x.hosting, x.resumed = 0, 7, true
	b := x.comes(1, "playing")
	if got := b.out.heard(); !slices.Contains(got, "role 1 0 7") {
		t.Fatal("the player is not told who hosts: ", got)
	}
	x.later(hostAway + time.Second)
	if x.host != 0 || x.hosting != 7 {
		t.Fatal("the host was not waited for: ", x.host, x.hosting)
	}
	a := x.comes(0, "hosting 7")
	if x.host != 0 || !x.up || x.hosting != 7 || x.resumed {
		t.Fatal(x.host, x.up, x.hosting, x.resumed)
	}
	x.says(b, "reach")
	if got := a.out.heard(); !slices.ContainsFunc(got, func(l string) bool { return strings.HasPrefix(l, fmt.Sprint(kindOpened, " ")) }) {
		t.Fatal("the player is not let to the host: ", got)
	}

	y := sitDown(t, 3) // (the host does not come back: another one goes on, and the count goes on from where it was)
	y.host, y.hosting, y.resumed = 0, 7, true
	y.comes(1, "playing")
	y.later(hostBack + time.Second)
	if y.host != 1 || y.hosting != 8 {
		t.Fatal(y.host, y.hosting)
	}

	z := sitDown(t, 3) // (a host was being chosen: that goes on at once)
	z.host, z.hosting, z.resumed = -1, 7, true
	z.comes(1, "playing")
	z.later(time.Second)
	if z.host != 1 || z.hosting != 8 {
		t.Fatal(z.host, z.hosting)
	}

	w := sitDown(t, 3) // (the host's page was loaded anew meanwhile: its game is gone, the other player goes on)
	w.host, w.hosting, w.resumed = 0, 7, true
	w.comes(1, "playing")
	w.comes(0, "none")
	w.later(time.Second)
	if w.host != 1 || w.hosting != 8 {
		t.Fatal(w.host, w.hosting)
	}
}

func TestServerLeaves(t *testing.T) { // (it stops to be started again: the pages are told, a save on its way is waited for, the hosts are written down)
	s, _, _ := setUp(t)
	a := s.games
	a.limits = func(string) (int, int) { return 0, 0 }
	g, idle := &game{ID: "ABCDEFGHIJ", Seats: make([]seat, 2)}, &game{ID: "BBCDEFGHIJ", Seats: make([]seat, 2)}
	a.all = append(a.all, g, idle)
	r, err := a.open(g, 0)
	if err != nil {
		t.Fatal(err)
	}
	x := &table{T: t, room: r, ended: map[*guest]bool{}}
	host := x.comes(0, "none")
	x.says(host, "stand hosting 1")
	player := x.comes(1, "none")
	player.out.heard()
	if a.savesComing() {
		t.Fatal("no save is on its way")
	}
	x.says(host, "save 4 8")
	if !a.savesComing() {
		t.Fatal("a save is on its way")
	}
	if !r.hear(host, kindData, 0, []byte("12345678")) || a.savesComing() {
		t.Fatal("the save is there")
	}
	a.say("update")
	if got := player.out.heard(); !slices.Contains(got, "update") {
		t.Fatal(got)
	}
	a.handOver()
	if _, err := os.Stat(a.handoverFile()); err != nil {
		t.Fatal(err)
	}

	next := &games{data: a.data, all: a.all} // (the server that comes)
	next.resume()
	if _, err := os.Stat(a.handoverFile()); err == nil {
		t.Fatal("read once")
	}
	if was, is := next.handed.take(g.ID); !is || was.Host != 0 || was.Hosting != 1 {
		t.Fatal(was, is)
	}
	if _, is := next.handed.take(g.ID); is {
		t.Fatal("once for a game")
	}
	if _, is := next.handed.take(idle.ID); is {
		t.Fatal("nobody was in that game")
	}

	os.WriteFile(a.handoverFile(), []byte(`{"At":"2020-01-01T00:00:00Z","Rooms":{"ABCDEFGHIJ":{"Host":0,"Hosting":5}}}`), 0o600) // (an old one)
	next.resume()
	if _, is := next.handed.take(g.ID); is {
		t.Fatal("too old to count")
	}
	os.WriteFile(a.handoverFile(), []byte(`{"At":"`+time.Now().Format(time.RFC3339)+`","Rooms":{"ABCDEFGHIJ":{"Host":7,"Hosting":5},"ZZZZZZZZZZ":{"Host":0,"Hosting":1}}}`), 0o600)
	next.resume()
	if _, is := next.handed.take(g.ID); is {
		t.Fatal("no such seat")
	}
}

// (the tests name channels by number: here a link's first is 1. On a real server it is a number of the link's own)
func init() { firstChannel = func() uint32 { return 0 } }

// A link's channels do not begin at 1: a page that links again to a server that was started anew gets other numbers than it had.
func TestChannelNumbers(t *testing.T) {
	old := firstChannel
	defer func() { firstChannel = old }()
	firstChannel = func() uint32 { return 5000 }
	a, b := &guest{}, &guest{}
	if n := a.number(); n != 5001 || a.number() != 5002 || b.number() != 5001 {
		t.Fatal(n)
	}
}
