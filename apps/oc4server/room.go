package main

import (
	"bufio"
	"bytes"
	"cmp"
	"context"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"log"
	"maps"
	mrand "math/rand/v2"
	"net/http"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/coder/websocket"
)

// The players of a game who are linked to the server. One of them hosts it: their computer has the game, the others reach it
// through here. The server says who that is, keeps the save of each turn, and never plays itself. Every player has one link, made
// of pieces as in apps/oc4core/Door.h: [kind][channel, 4 bytes][length, 4 bytes][data]; channel 0 is the server's own.
type room struct {
	stun string // (who tells a page its address as others see it)
	game *game
	made func() (string, []byte) // what a host begins from: the settings, and the save (none: a new game)
	keep func(turn int, save []byte) error
	drop func(turn int) // (that turn's save is not to be gone on from)

	referee atomic.Bool  // (is there one)
	people  atomic.Int32 // the players here (read without r.mu, which is the first of the three to be taken: then games.mu, then game.mu)

	mu      sync.Mutex
	here    map[int]*guest // by their seat
	host    int            // whose it is to host (-1: nobody's), also while their link is broken for a moment
	hosting uint32         // counts the hosts
	up      bool           // (the host's game is there: the others can be let to it)
	since   time.Time      // the host chosen, or their link broken
	lost    time.Time      // when a player's link last broke, without their leaving
	ended   bool
	votes   map[int]int               // who should host, by who says so (nil: no vote)
	until   time.Time                 // the vote's end
	tried   map[int]bool              // (who was to host and did not get the game up)
	checks  map[string]map[int]string // what each player's game came to, by "turn frame": all the same, or one has become another
	resumed bool                      // (this server was started in the middle of the game, and nobody hosts it yet: handover.go)
	// Direct links (links.go): how often one between two seats did not come about or broke, since when the host's game is up, what
	// the pages were last told, and which hosts the players were asked about once.
	fails           map[[2]int]int // (by the host's seat and the player's)
	upAt            time.Time
	said, saidState string
	saidAt          time.Time
	asked           map[int]bool

	// Watchers (watch.go): never in `here`, never people of the game.
	watching     map[int]*guest       // by their number (firstWatcher and up)
	watched      atomic.Int32         // how many (read without r.mu)
	watches      bool                 // (the host's game said that it can show the game to watchers)
	kicks        map[int]map[int]bool // the votes to send a watcher away: by watcher, who said yes
	away         []string             // the accounts voted away, for as long as the room is there
	toldWatchers string               // (what those who play were told last)
	watchHost    atomic.Int32         // (for the lobby, read without r.mu: whether whoever hosts now can be watched. watch.go)

	// Substitute referees (subs.go): who stands by, never in `here`.
	standing    map[string]*guest // by account
	standingNow atomic.Pointer[map[string]bool]
	subVotes    map[int]string      // by seat: the account voted for, or "wait"
	refGone     time.Time           // (when the referee's page went; zero: it is here, or the game has none)
	promoted    string              // (the substitute who is the referee now, until their page hosts)
	toldSubs    map[int]string      // (what each player was told last)
	subs        func() []substitute // (the game's line of them)
	promote     func(account string) bool
	onWatch     func(account string) // (one more has watched the game: watch.go)
}

const (
	hostAway = 5 * time.Second  // a host's link that is made again within so long: nothing has happened
	hostBack = 20 * time.Second // the same after the server itself was started again: every page has to find it first
	hostLoad = 3 * time.Minute  // a host has the game up by then
	voteTime = 60 * time.Second
	silent   = 25 * time.Second // (a page that does not answer the beat, though its link is there, is not there itself)
)

// The referee: a program of somebody's (referee.mjs) that hosts the game and has no seat in it.
const refereeSeat = 99

type guest struct {
	seat   int
	name   string
	stands string // "": not said yet; none, playing, hosting
	heard  time.Time
	direct string // what their page said of direct links: "1" yes, "0" no, "": nothing (a page before 0.11, or a program)
	able   string // whether their page found a way out by itself: "": not said; 0 none, 1 its own network only, 2 the internet
	ping   time.Duration
	wants  bool // (to be linked to the host's game once it is up)
	out    *outbox
	end    context.CancelFunc

	channels map[uint32]*pair // (of the present link to the host: a player has one, the host one for each player)
	next     uint32
	saving   []byte // (a save on its way here: `size` bytes in all, `got` so far; of one who does not host nothing is kept)
	size     int
	got      int
	turn     int
	keeps    bool
	refused  bool

	reaches, often *limiter
	queued         atomic.Int64 // what of theirs waits for others

	watcher bool   // (watch.go: no seat, no say)
	standby bool   // (subs.go: a substitute referee who waits, and sees nothing)
	account string // (a watcher's, or theirs)
}

func (g *guest) unsave() {
	allWaits.Add(-int64(len(g.saving)))
	g.saving, g.size, g.got = nil, 0, 0
}

type pair struct {
	host, player     *guest
	atHost, atPlayer uint32
	said             cutter
	signals          int
	tried            bool // (the two were told to look for a direct way)
	direct, failed   bool // (they have one; it did not come about, or broke)
}

func newRoom(g *game) *room {
	return &room{game: g, here: map[int]*guest{}, host: -1, since: time.Now(), tried: map[int]bool{}, checks: map[string]map[int]string{}, fails: map[[2]int]int{}, asked: map[int]bool{}}
}

func (g *guest) order(line string) { g.out.put(kindOrder, 0, []byte(line)) }

func (r *room) all(line string) {
	for _, g := range r.here {
		g.order(line)
	}
}

func (r *room) role(g *guest) { g.order(fmt.Sprintf("role %d %d %d", g.seat, r.host, r.hosting)) }

func (r *room) join(g *guest) bool {
	if g.watcher {
		return r.joinWatcher(g)
	}
	if g.standby {
		return r.joinStandby(g)
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.ended {
		return false
	}
	if before := r.here[g.seat]; before != nil { // (the page opened once more takes over from the one before)
		if g.seat == refereeSeat { // (two of those would take it from each other for ever: each links again by itself)
			r.refuse(before, "Another page or program has gone on as this game's referee.")
		} else {
			r.gone(before)
			before.end()
		}
	}
	g.channels, g.heard = map[uint32]*pair{}, time.Now()
	g.reaches, g.often = newLimiter(5, time.Second), newLimiter(2000, 10*time.Millisecond)
	r.here[g.seat] = g
	r.counted()
	if g.says() { // (a page that knows of the players' choice: it may say more of it, and has the helper to try with)
		g.order("knows direct " + r.stun)
	}
	return true
}

// They are told why, and do not come again by themselves.
func (r *room) refuse(g *guest, why string) { // (r.mu held)
	r.gone(g)
	g.refused = true
	g.order("refused " + why)
	g.out.last()
}

func (r *room) leave(g *guest) {
	if g.watcher {
		r.leaveWatcher(g)
		return
	}
	if g.standby {
		r.leaveStandby(g)
		return
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.here[g.seat] == g && g.seat != refereeSeat {
		r.lost = time.Now()
	}
	r.gone(g)
	r.look(time.Now())
}

func (r *room) gone(g *guest) {
	if r.here[g.seat] != g {
		return
	}
	delete(r.here, g.seat)
	r.counted()
	g.unsave()
	for _, p := range g.channels {
		r.part(p)
	}
	delete(r.votes, g.seat)
	if g.seat == r.host {
		r.up = false
		r.since = time.Now()
		r.unhost()
	}
	if len(r.here) == 0 { // (watchers alone do not keep a game)
		for _, w := range r.watching {
			r.unwatch(w, notPlayed)
		}
	} else if len(r.watching) > 0 {
		r.tellWatchers() // (one fewer who may vote)
	}
}

func (r *room) part(p *pair) {
	delete(p.host.channels, p.atHost)
	delete(p.player.channels, p.atPlayer)
	p.host.out.put(kindClosed, p.atHost, nil)
	p.player.out.put(kindClosed, p.atPlayer, nil)
}

// Called at each change, and every second.
func (r *room) look(now time.Time) {
	if r.ended || len(r.here) == 0 {
		r.watchHost.Store(watchUnknown)
		return
	}
	defer r.watchChance()
	r.hosts(now)
	r.links(now)
	r.substitute(now)
}

func (r *room) hosts(now time.Time) {
	referee := r.here[refereeSeat]
	if referee != nil && (referee.stands != "none" || r.tried[refereeSeat]) {
		referee = nil
	}
	only := r.game.Settings.Referee
	if host := r.here[r.host]; host != nil {
		if r.up || only || now.Sub(r.since) < hostLoad {
			r.open(now)
			return
		}
		r.tried[r.host] = true // (it does not get the game up)
		r.host = -1
	} else if wait := r.awaits(); (r.host >= 0 || r.hosting == 0 && r.goesOn()) && now.Sub(r.since) < wait {
		return
	}
	r.resumed = false
	// The host is gone. Who plays on has the game as it is: one of them. Who has only opened the page begins from the save.
	may := func(stands string, again bool) []*guest {
		out := []*guest{}
		for seat := range len(r.game.Seats) {
			if g := r.here[seat]; g != nil && g.stands == stands && (again || !r.tried[seat]) {
				out = append(out, g)
			}
		}
		return out
	}
	playing := may("playing", false)
	if len(playing) == 0 {
		playing = may("playing", true)
	}
	if only { // (nobody else may, whatever the referee does)
		if g := r.here[refereeSeat]; g != nil && g.stands == "none" {
			r.choose(g, now)
			r.refereeBack()
		} else if r.refereeGone(now); r.host != -1 {
			r.host = -1
			for _, g := range playing {
				g.order("waits")
			}
		}
		return
	}
	switch {
	case referee != nil && len(playing) == 0:
		r.choose(referee, now)
	case referee != nil: // (a player has the game as it is; the referee has it from them as the next turn begins)
		r.votes = nil
		r.choose(slices.MinFunc(playing, func(a, b *guest) int { return cmp.Compare(a.ping, b.ping) }), now)
	case len(playing) > 1:
		r.vote(now, playing)
	case len(playing) == 1:
		r.choose(playing[0], now)
	default:
		waiting := may("none", false)
		if len(waiting) == 0 {
			waiting = may("none", true)
		}
		if len(waiting) > 0 {
			r.choose(waiting[0], now)
		}
	}
}

// For how long a host that is not here is waited for before another one is looked for.
func (r *room) awaits() time.Duration {
	if r.resumed || r.hosting == 0 {
		return hostBack
	}
	return hostAway
}

func (r *room) may(seat int) bool { return !r.game.Settings.Referee || seat == refereeSeat } // (host this game)

// (somebody comes who is in the middle of the game: this server was started again, and their host is about to come too)
func (r *room) goesOn() bool {
	for _, g := range r.here {
		if g.stands != "playing" && g.stands != "" {
			return false
		}
	}
	return true
}

// Those who play say who goes on as host. Over once all have said it or the time is up: who has the most votes, then the best line.
func (r *room) vote(now time.Time, playing []*guest) {
	if r.votes == nil {
		r.votes = map[int]int{}
		r.until = now.Add(voteTime)
		r.host = -1
	}
	count := map[int]int{}
	for _, seat := range r.votes {
		count[seat]++
	}
	var best *guest
	for _, g := range playing {
		if best == nil || count[g.seat] > count[best.seat] || count[g.seat] == count[best.seat] && g.ping < best.ping {
			best = g
		}
	}
	if len(r.votes) >= len(playing) || 2*count[best.seat] > len(playing) || !now.Before(r.until) {
		r.choose(best, now)
		return
	}
	said := []string{"vote", strconv.Itoa(int(r.until.Sub(now).Round(time.Second) / time.Second))}
	for _, g := range playing {
		said = append(said, fmt.Sprintf("%d:%d", g.seat, count[g.seat]))
	}
	for _, g := range playing {
		mine := -1
		if seat, is := r.votes[g.seat]; is {
			mine = seat
		}
		g.order(strings.Join(said, " ") + " mine:" + strconv.Itoa(mine))
	}
}

func (r *room) choose(g *guest, now time.Time) {
	for _, p := range r.pairs() {
		r.part(p)
	}
	r.votes = nil
	r.unhost()
	r.host, r.up, r.since, r.resumed = g.seat, false, now, false
	r.hosting++
	log.Printf("game %s: seat %d hosts (%s)", r.game.ID, g.seat, g.stands)
	if g.stands == "none" {
		settings, save := r.made()
		g.order(fmt.Sprintf("begin %d\n%s", len(save), settings))
		for part := range bytesOf(save, pieceMost) {
			g.out.put(kindData, 0, part)
		}
	}
	for _, o := range r.here {
		r.role(o)
	}
}

func (r *room) pairs() []*pair {
	all := []*pair{}
	for _, g := range r.here {
		for _, p := range g.channels {
			if p.player == g {
				all = append(all, p)
			}
		}
	}
	return all
}

// The number of a link's next channel. They begin at a number of the link's own: a page that links again, also to a server that has
// been started anew meanwhile, is never given a number that it still knows an earlier channel by (it would end the new one for the old).
var firstChannel = func() uint32 { return 1<<16 + mrand.Uint32N(1<<29) }

func (g *guest) number() uint32 {
	if g.next == 0 {
		g.next = firstChannel()
	}
	g.next++
	return g.next
}

// The host's game is up: who waits for it is let to it.
func (r *room) open(now time.Time) {
	host := r.here[r.host]
	if host == nil || !r.up {
		return
	}
	for _, g := range r.here {
		if g != host && g.wants && g.reaches.take("") { // (who asks again and again waits: look comes each second)
			g.wants = false
			for _, p := range g.channels {
				r.part(p)
			}
			p := &pair{host: host, player: g, atHost: host.number(), atPlayer: g.number()}
			host.channels[p.atHost], g.channels[p.atPlayer] = p, p
			host.out.put(kindOpened, p.atHost, []byte(fmt.Sprintf("%d %s", g.seat, g.name)))
			g.out.put(kindOpened, p.atPlayer, nil)
			r.offer(p)
		}
	}
}

// One piece of what a player's program says. False: it is not the game's, the link is to end.
func (r *room) hear(g *guest, kind byte, channel uint32, data []byte) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	if g.watcher {
		if r.watching[g.seat] != g {
			return g.refused
		}
		g.heard = time.Now()
		return r.heardWatcher(g, kind, channel, data)
	}
	if g.standby {
		if r.standing[g.account] != g {
			return g.refused
		}
		g.heard = time.Now()
		return r.heardStandby(g, kind, data)
	}
	if r.here[g.seat] != g {
		return g.refused // (what they still say is not listened to, until they have heard why)
	}
	g.heard = time.Now()
	hosts := g.seat == r.host && r.up
	if kind != kindData && !g.often.take("") || !hosts && g.queued.Load() > waitsFair { // (more than anybody plays)
		return false
	}
	switch kind {
	case kindOrder:
		return r.told(g, string(data), hosts)
	case kindData:
		if channel == 0 {
			return r.saved(g, data, hosts)
		}
		p := g.channels[channel]
		if p == nil { // (closed a moment ago)
			return true
		}
		if p.host == g && p.player.watcher { // (a watcher's game goes directly, never through here)
			r.part(p)
		} else if p.host == g {
			p.player.out.from(g, kindData, p.atPlayer, data)
		} else if !p.said.pass(data) {
			return false
		} else {
			p.host.out.from(g, kindData, p.atHost, data)
		}
	case kindSwitch:
		if p := g.channels[channel]; p != nil && len(data) == 0 && p.tried {
			p.direct = true
			if p.host == g {
				p.player.out.from(g, kindSwitch, p.atPlayer, nil)
			} else {
				p.host.out.from(g, kindSwitch, p.atHost, nil)
			}
		}
	case kindClosed:
		if p := g.channels[channel]; p != nil {
			r.part(p)
		}
	default:
		return false
	}
	return true
}

func (r *room) told(g *guest, line string, hosts bool) bool {
	word, rest, _ := strings.Cut(line, " ")
	now := time.Now()
	switch word {
	case "stand":
		how, count, _ := strings.Cut(rest, " ")
		if how != "none" && how != "playing" && how != "hosting" {
			return false
		}
		first := g.stands == ""
		g.stands = how
		if len(r.watching) > 0 { // (who may vote has changed, or one more is to hear it)
			if first {
				r.toldWatchers = ""
			}
			r.tellWatchers()
		}
		if how == "none" && first && g.seat == r.host {
			r.host, r.up = -1, false // (its page was loaded anew: its game is gone)
		} else if first && r.host >= 0 {
			r.role(g)
		}
		if how == "hosting" {
			n, _ := strconv.ParseUint(count, 10, 32)
			if r.hosting == 0 && r.host < 0 && n > 0 && r.may(g.seat) { // (the server was started again, the game went on)
				r.host, r.hosting = g.seat, uint32(n)
				for _, o := range r.here {
					r.role(o)
				}
			}
			if g.seat == r.host && uint32(n) == r.hosting {
				if !r.up {
					r.upAt = now
				}
				r.up, r.resumed = true, false
				clear(r.tried)
				r.open(now)
				for _, w := range r.watching { // (they ask again)
					w.order("watch again")
				}
			} else {
				g.stands = "playing" // (it hosted once; another does now, or is to)
			}
		}
		r.look(now)
	case "reach":
		g.wants = true
		r.open(now)
	case "vote":
		if seat, err := strconv.Atoi(rest); err == nil && r.votes != nil && g.stands == "playing" && r.here[seat] != nil && r.here[seat].stands == "playing" {
			r.votes[g.seat] = seat
			r.look(now)
		}
	case "give": // (the players voted, and have been told: Net.cpp, stepMove)
		if seat, err := strconv.Atoi(rest); err == nil && hosts && r.here[seat] != nil && seat != g.seat && r.may(seat) {
			g.stands = "playing"
			r.choose(r.here[seat], now)
		}
	case "status":
		if hosts {
			r.game.said(rest)
		}
	case "beat":
	case "signal": // (for the other page: how it can be reached)
		number, words, _ := strings.Cut(rest, " ")
		n, err := strconv.ParseUint(number, 10, 32)
		if err != nil || len(words) > 8<<10 {
			return false
		}
		if p := g.channels[uint32(n)]; p != nil && p.tried { // (only between two who both chose direct links: it has their addresses)
			if p.signals++; p.signals > 100 {
				return false
			}
			if p.host == g {
				p.player.out.from(g, kindOrder, 0, fmt.Appendf(nil, "signal %d %s", p.atPlayer, words))
			} else {
				p.host.out.from(g, kindOrder, 0, fmt.Appendf(nil, "signal %d %s", p.atHost, words))
			}
		}
	case "indirect": // (no direct way between these two)
		number, _, _ := strings.Cut(rest, " ")
		if n, err := strconv.ParseUint(number, 10, 32); err == nil {
			if p := g.channels[uint32(n)]; p != nil && p.player.watcher {
				r.watcherIndirect(p)
			} else {
				r.failed(p)
			}
		}
	case "watchable": // (the host's game can show the game to watchers: 1, or not any more: 0)
		if hosts {
			r.watches = rest == "1"
			if !r.watches {
				r.unhost()
			} else {
				for _, w := range r.watching {
					if len(w.channels) == 0 {
						w.order("watch again")
					}
				}
			}
		}
	case "substitute": // (subs.go: who is to be the referee, the referee's page gone)
		return r.subVote(g, rest)
	case "kick": // (a vote to send a watcher away)
		if seat, err := strconv.Atoi(rest); err == nil {
			r.kick(g, seat)
		}
	case "direct": // (the player's choice, changed in the game)
		if rest != "0" && rest != "1" {
			return false
		}
		r.chose(g, rest)
		r.links(now)
	case "able":
		if rest != "0" && rest != "1" && rest != "2" {
			return false
		}
		g.able = rest
	case "leave":
		r.gone(g)
		g.end()
		if g.seat == r.host {
			r.host = -1
		}
		r.look(now)
	case "check":
		if len(rest) > 60 {
			return false
		}
		return r.check(g, strings.Fields(rest))
	case "save":
		turn, size, _ := strings.Cut(rest, " ")
		at, err := strconv.ParseUint(turn, 10, 16)
		n, wrong := strconv.Atoi(size)
		if err != nil || wrong != nil || n <= 0 || n > turnMost {
			return false
		}
		g.unsave()
		g.size, g.turn, g.keeps = n, int(at), hosts
	default:
		return false
	}
	return true
}

// "<turn> <frame> <number>": the same number in every game, or they have parted. The players' games find that out by themselves
// and take the host's (Net.cpp); here it is written down, and a turn at which the host's game was alone against two others or
// more is not gone on from.
func (r *room) check(g *guest, words []string) bool {
	if len(words) != 3 {
		return false
	}
	turn, err := strconv.ParseUint(words[0], 10, 16)
	if err != nil {
		return false
	}
	at := words[0] + " " + words[1]
	if r.checks[at] == nil {
		if len(r.checks) >= 4 {
			clear(r.checks)
		}
		r.checks[at] = map[int]string{}
	}
	said := r.checks[at]
	said[g.seat] = words[2]
	count := map[string]int{}
	for _, number := range said {
		count[number]++
	}
	if len(count) < 2 {
		return true
	}
	log.Printf("game %s: not the same for all at turn %d: %v", r.game.ID, turn, said)
	if own := said[r.host]; own != "" && count[own] == 1 {
		for _, many := range count {
			if many >= 2 {
				log.Printf("game %s: turn %d is the host's alone, its save is left out", r.game.ID, turn)
				r.drop(int(turn))
				return true
			}
		}
	}
	return true
}

func (r *room) saved(g *guest, data []byte, hosts bool) bool {
	if len(data) == 0 || g.got+len(data) > g.size {
		return false
	}
	if g.got += len(data); g.keeps {
		if allWaits.Add(int64(len(data))) > waitsAll && g.got > waitsFair {
			allWaits.Add(-int64(len(data)))
			return false
		}
		g.saving = append(g.saving, data...)
	}
	if g.got == g.size {
		save, keeps := g.saving, g.keeps
		g.unsave()
		if hosts && keeps {
			if err := r.keep(g.turn, save); err != nil {
				log.Printf("game %s: the save could not be kept: %v", r.game.ID, err)
			} else if o := r.here[refereeSeat]; o != nil && o.stands == "none" && !r.tried[refereeSeat] {
				r.choose(o, time.Now())
			}
		}
	}
	return true
}

// A seat that is nobody's any more: the host's game gives it to the computer.
func (r *room) vacant(seat int) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if g := r.here[seat]; g != nil {
		r.gone(g)
		g.end()
	}
	if seat == r.host { // (it does not come back)
		r.host = -1
	}
	if host := r.here[r.host]; host != nil {
		host.order("vacant " + strconv.Itoa(seat))
	}
	r.look(time.Now())
}

// All leave: the game is deleted (`forGood`), or the server stops or takes another state.
func (r *room) close(forGood bool) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.ended = true
	for _, g := range r.here {
		if forGood {
			g.order("end")
		}
		g.out.last()
	}
	for _, g := range r.watching {
		g.order("unwatchable " + notPlayed)
		g.out.last()
	}
}

func (r *room) count() int { return int(r.people.Load()) }

func (r *room) refereed() bool { return r.referee.Load() }

func (r *room) counted() { // (r.mu held)
	n := len(r.here)
	if r.here[refereeSeat] != nil { // (alone it only waits)
		n--
	}
	r.people.Store(int32(n))
	r.referee.Store(r.here[refereeSeat] != nil)
}

// What waits to be sent to a player: nobody waits for a slow one, and one who is too slow is let go.
type outbox struct {
	mu      sync.Mutex
	changed sync.Cond
	waiting []piece
	size    int
	ended   bool
}

type piece struct {
	b    []byte
	from *guest // (nil: the server)
}

func (p piece) costs() int { return len(p.b) + pieceCosts }

var allWaits atomic.Int64 // what waits in the memory of this server, for all

func (o *outbox) count(p piece, n int) { // (o.mu held)
	o.size += n * p.costs()
	allWaits.Add(int64(n * p.costs()))
	if p.from != nil {
		p.from.queued.Add(int64(n * p.costs()))
	}
}

// (nobody takes it any more)
func (o *outbox) drop() {
	o.mu.Lock()
	defer o.mu.Unlock()
	o.empty()
}

func (o *outbox) empty() { // (o.mu held)
	for _, p := range o.waiting {
		o.count(p, -1)
	}
	o.ended, o.waiting = true, nil
	o.changed.Signal()
}

func newOutbox() *outbox {
	o := &outbox{}
	o.changed.L = &o.mu
	return o
}

func (o *outbox) put(kind byte, channel uint32, data []byte) { o.from(nil, kind, channel, data) }

func (o *outbox) from(sender *guest, kind byte, channel uint32, data []byte) {
	b := make([]byte, 9, 9+len(data))
	b[0] = kind
	binary.LittleEndian.PutUint32(b[1:], channel)
	binary.LittleEndian.PutUint32(b[5:], uint32(len(data)))
	b = append(b, data...)
	o.mu.Lock()
	defer o.mu.Unlock()
	if o.ended {
		return
	}
	p := piece{b, sender}
	o.waiting = append(o.waiting, p)
	o.count(p, 1)
	if o.size > waitsMost || o.size > waitsFair && allWaits.Load() > waitsAll {
		o.empty()
	}
	o.changed.Signal()
}

// (nothing more is taken; what waits still goes out)
func (o *outbox) last() {
	o.mu.Lock()
	o.ended = true
	o.changed.Signal()
	o.mu.Unlock()
}

// All that waits, up to a size (nil: the end).
func (o *outbox) take() []byte {
	o.mu.Lock()
	defer o.mu.Unlock()
	for len(o.waiting) == 0 {
		if o.ended {
			return nil
		}
		o.changed.Wait()
	}
	all := []byte{}
	for len(o.waiting) > 0 && (len(all) == 0 || len(all)+len(o.waiting[0].b) < 256<<10) {
		all = append(all, o.waiting[0].b...)
		o.count(o.waiting[0], -1)
		o.waiting = o.waiting[1:]
	}
	return all
}

// A player's link, for as long as it lasts.
func (r *room) serve(ctx context.Context, cancel context.CancelFunc, socket *websocket.Conn, g *guest, still func() bool) {
	defer cancel()
	g.out, g.end = newOutbox(), cancel
	if !r.join(g) {
		return
	}
	defer r.leave(g)
	defer g.out.last()
	go func() {
		defer g.out.drop()
		defer cancel()
		for {
			b := g.out.take()
			if b == nil {
				time.Sleep(200 * time.Millisecond) // (the last words arrive before the link ends)
				return
			}
			late, done := context.WithTimeout(ctx, 30*time.Second)
			err := socket.Write(late, websocket.MessageBinary, b)
			done()
			if err != nil {
				return
			}
		}
	}()
	go func() {
		beat := time.NewTicker(10 * time.Second)
		defer beat.Stop()
		for {
			sent := time.Now()
			late, done := context.WithTimeout(ctx, 20*time.Second)
			err := socket.Ping(late)
			done()
			if err != nil {
				cancel()
				return
			}
			r.mu.Lock()
			g.ping = time.Since(sent)
			r.mu.Unlock()
			g.order("beat")
			r.mu.Lock()
			asleep := time.Since(g.heard) > silent
			again := (g.watcher || g.standby) && !g.refused // (a link without a seat that is not being told why it ends)
			r.mu.Unlock()
			if asleep || again && !still() { // (a watcher who has had a seat, or is blocked; one who stands by and is out of line)
				cancel()
				return
			}
			select {
			case <-ctx.Done():
				return
			case <-beat.C:
			}
		}
	}()
	if !still() { // (blocked, or the seat lost, meanwhile)
		return
	}
	in := bufio.NewReaderSize(websocket.NetConn(ctx, socket, websocket.MessageBinary), 64<<10)
	head := make([]byte, 9)
	for {
		if _, err := io.ReadFull(in, head); err != nil {
			return
		}
		size := binary.LittleEndian.Uint32(head[5:])
		if size > pieceMost {
			return
		}
		data := make([]byte, size)
		if _, err := io.ReadFull(in, data); err != nil {
			return
		}
		if !r.hear(g, head[0], binary.LittleEndian.Uint32(head[1:]), data) {
			who := fmt.Sprintf("seat %d", g.seat)
			if g.watcher || g.standby { // (no seat: what they are)
				who = map[bool]string{true: "a watcher", false: "a substitute referee"}[g.watcher]
			}
			log.Printf("game %s: %s sent something that is not the game's (%s): the link is ended", r.game.ID, who, whatNot(head[0], data))
			return
		}
	}
}

// A player's page in the game.
func (s *server) play(w http.ResponseWriter, r *http.Request, u *account) {
	g := s.games.get(r.PathValue("id"))
	if g == nil || !s.games.entered(g, u) {
		fail(w, http.StatusForbidden, "Enter the game in the lobby first.")
		return
	}
	if !s.plays.take(u.ID) {
		fail(w, http.StatusTooManyRequests, "Too many links. Wait a minute.")
		return
	}
	if judge := s.games.judge(g); judge != "" && same(judge, u.ID) {
		s.playReferee(w, r, u, g)
		return
	}
	number, who := s.games.place(g, u.ID)
	if number < 0 || s.games.begin(g, false) != nil {
		fail(w, http.StatusForbidden, "Take a seat in the lobby first.")
		return
	}
	s.sit(w, r, g, &guest{seat: number, name: who.Name}, func() bool {
		now, _ := s.games.place(g, u.ID)
		return now == number && !s.accounts.blocked(u.ID)
	})
}

func (s *server) sit(w http.ResponseWriter, r *http.Request, g *game, who *guest, still func() bool) {
	if s.games.leaving.Load() {
		w.Header().Set("Retry-After", "2")
		fail(w, http.StatusServiceUnavailable, "The server is being updated. Try again in a moment.")
		return
	}
	edition, _ := strconv.Atoi(r.URL.Query().Get("edition"))                   // (pages before 0.10.0 do not say it: they know a game as it was made)
	if direct := r.URL.Query().Get("direct"); direct == "0" || direct == "1" { // (pages before 0.11.0 do not say it: links.go)
		who.direct = direct
	}
	room, err := s.games.open(g, edition)
	if err != nil { // (said on the link: a page is not told why there is none, and would try for ever)
		if socket, no := websocket.Accept(w, r, &websocket.AcceptOptions{Subprotocols: []string{keyWord}, OriginPatterns: s.pages}); no == nil {
			defer socket.CloseNow()
			late, done := context.WithTimeout(context.Background(), 10*time.Second)
			defer done()
			if err != errUpdated { // (no room just now: a game that runs in the page is not to end for that, it tries again)
				if _, first, no := socket.Read(late); no != nil || !bytes.Contains(first, []byte("stand none")) {
					return
				}
			}
			socket.Write(late, websocket.MessageBinary, refusal(err.Error()).pieces())
			socket.Close(websocket.StatusNormalClosure, "")
		}
		return
	}
	socket, err := websocket.Accept(w, r, &websocket.AcceptOptions{Subprotocols: []string{keyWord}, OriginPatterns: s.pages})
	if err != nil {
		return
	}
	defer socket.CloseNow()
	socket.SetReadLimit(1 << 20)
	ctx, cancel := context.WithCancel(context.Background())
	room.serve(ctx, cancel, socket, who, still)
}

// The game's referee comes with the key its maker was given.
func (s *server) referee(w http.ResponseWriter, r *http.Request) {
	key := keyOf(r)
	g := s.games.get(r.PathValue("id"))
	if key == "" || g == nil || !s.games.referees(g, key) {
		fail(w, http.StatusForbidden, "This is not the key of the game's referee.")
		return
	}
	s.sit(w, r, g, &guest{seat: refereeSeat, name: "Referee"}, func() bool { return s.games.referees(g, key) })
}

func (a *games) referees(g *game, key string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	return g.Started && g.Referee != "" && same(hashOf(key), g.Referee)
}

// A new key for the referee; one who came with the key before is out.
func (a *games) newReferee(g *game) string {
	key := random() + random()
	a.mu.Lock()
	g.Referee = hashOf(key)
	a.keep(g)
	a.mu.Unlock()
	g.dismiss()
	return key
}

// What the game's host begins it from: its settings as the program's options, a line each, and its save if it has one.
func (a *games) beginning(g *game) (string, []byte) {
	a.mu.Lock()
	defer a.mu.Unlock()
	of := g.Settings
	lines := []string{"--humans", strconv.Itoa(len(g.Seats)), "--away", strconv.Itoa(of.Wait), "50", "--turn-timer", strconv.Itoa(of.Timer)}
	if of.Secret { // (a referee older than hidden games does not know the word and ends, and so does a page that would host)
		lines = append(lines, "--secret")
	}
	vacant := []string{}
	for i, s := range g.Seats {
		if s.Owner == "" {
			vacant = append(vacant, strconv.Itoa(i))
		} else {
			lines = append(lines, "--seat-name", fmt.Sprintf("%d=%s", i, s.Name))
		}
	}
	if file := a.saved(g); isSave(file) {
		if save, err := os.ReadFile(file); err == nil && len(save) > 0 {
			for i := len(g.Seats); i < 18; i++ { // (a save may have more people in it than the game has seats: nobody waits for them)
				vacant = append(vacant, strconv.Itoa(i))
			}
			if len(vacant) > 0 {
				lines = append(lines, "--vacant", strings.Join(vacant, ","))
			}
			return strings.Join(lines, "\n"), a.unlocked(g, save)
		}
	}
	if len(vacant) > 0 {
		lines = append(lines, "--vacant", strings.Join(vacant, ","))
	}
	lines = append(lines, "--map", of.Map, "--size", strings.TrimPrefix(of.Size, "WORLDSIZE_"), "--speed", strings.TrimPrefix(of.Speed, "GAMESPEED_"),
		"--difficulty", strings.TrimPrefix(of.Difficulty, "HANDICAP_"), "--players", strconv.Itoa(of.Civs), "--seed", strconv.Itoa(g.Seed))
	for _, one := range [][2]string{{"--climate", of.Climate}, {"--sea", of.Sea}, {"--era", of.Era}} {
		if one[1] != "" {
			lines = append(lines, one[0], one[1])
		}
	}
	for _, what := range slices.Sorted(maps.Keys(of.Options)) {
		on := "0"
		if of.Options[what] {
			on = "1"
		}
		lines = append(lines, "--option", what+"="+on)
	}
	if len(of.Victories) > 0 {
		lines = append(lines, "--victories", strings.Join(of.Victories, ","))
	}
	for _, option := range slices.Sorted(maps.Keys(of.MapOptions)) {
		lines = append(lines, "--map-option", fmt.Sprintf("%d=%d", option, of.MapOptions[option]))
	}
	if of.StartPoints > 0 {
		lines = append(lines, "--advanced-start-points", strconv.Itoa(of.StartPoints))
	}
	for i, s := range g.Seats {
		lines = append(lines, "--slot", fmt.Sprintf("%d=human:%s:%s", i, s.Civ, s.Leader))
	}
	return strings.Join(lines, "\n"), nil
}

// The newest save is where it always was, the ones of the last turns lie beside it.
const turnsKept = 10

func (a *games) turns(g *game) string { return filepath.Join(a.folder(g), "turns") }

func (a *games) turnSaves(g *game) []int { // (the newest last)
	files, _ := os.ReadDir(a.turns(g))
	all := []int{}
	for _, f := range files {
		if name, is := strings.CutSuffix(f.Name(), ".CivBeyondSwordSave"); is {
			if turn, err := strconv.Atoi(name); err == nil {
				all = append(all, turn)
			}
		}
	}
	slices.Sort(all)
	return all
}

func (a *games) turnSave(g *game, turn int) string {
	return filepath.Join(a.turns(g), strconv.Itoa(turn)+".CivBeyondSwordSave")
}

func (a *games) keepSave(g *game, turn int, save []byte) error {
	if a.disk.Load() > a.diskMost {
		return errors.New("the server's games take all the disk they may")
	}
	save, err := g.locked(save)
	if err != nil {
		return err
	}
	if err := os.MkdirAll(a.turns(g), 0o700); err != nil {
		return err
	}
	if err := written(a.turnSave(g, turn), save); err != nil {
		return err
	}
	all := a.turnSaves(g)
	for _, old := range all { // (gone on from an earlier turn: what came after it then is not this game's any more)
		if old > turn {
			os.Remove(a.turnSave(g, old))
		}
	}
	all = slices.DeleteFunc(all, func(old int) bool { return old > turn })
	for len(all) > turnsKept {
		os.Remove(a.turnSave(g, all[0]))
		all = all[1:]
	}
	return written(a.saved(g), save)
}

// The save of a turn left out: the one before it is the newest.
func (a *games) dropSave(g *game, turn int) {
	all := slices.DeleteFunc(a.turnSaves(g), func(t int) bool { return t >= turn })
	if len(all) == 0 {
		return
	}
	save, err := os.ReadFile(a.turnSave(g, all[len(all)-1]))
	if err == nil {
		err = written(a.saved(g), save)
	}
	if err != nil {
		log.Print(err)
		return
	}
	os.Remove(a.turnSave(g, turn))
}

// (written beside it first: a server that stops meanwhile leaves the one before)
func written(file string, b []byte) error {
	if err := os.WriteFile(file+".part", b, 0o600); err != nil {
		return err
	}
	return os.Rename(file+".part", file)
}

// What a piece was that ended a link, for the log: its kind, and an order's first word only (signals carry addresses).
func whatNot(kind byte, data []byte) string {
	if kind != kindOrder {
		return fmt.Sprintf("kind %d, %d bytes", kind, len(data))
	}
	word, _, _ := strings.Cut(string(data), " ")
	if len(word) > 16 || strings.IndexFunc(word, func(c rune) bool { return c < 'a' || c > 'z' }) >= 0 {
		word = "?"
	}
	return fmt.Sprintf("order %q, %d bytes", word, len(data))
}
