package main

import (
	"context"
	"fmt"
	"log"
	"net/http"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/coder/websocket"
)

// Watchers: people who see a game being played and have no say in it (docs/spectator-plan.md). A watcher is linked to the host's
// game directly (WebRTC), never through here: this server only lets the two find each other, and passes nothing of the game on
// between them. Who can't be linked directly can't watch, and is told why. Watchers are not people of the game: they are never
// counted, never host, and have no vote but can be voted away by those who play.
const (
	watchersMost = 8   // a game's (the host's browser sends the game to each)
	firstWatcher = 100 // their numbers, beside the seats (0 to 17) and the referee's (99)
)

// Why a watcher can't watch now, as the page shows it (the word first, for the page's own text).
const (
	notWatchable = "off This game can't be watched: whoever made it did not allow it."
	notHidden    = "hidden A game with a referee can't be watched."
	notThrough   = "through This game goes through the server, and watching needs a direct link to the host."
	notByHost    = "host The player who hosts now has a version of the game that can't be watched, or a link that goes through the server. Watching needs a direct link to the host."
	notDirect    = "direct No direct link to the host could be made from your network. Watching needs one."
	notRoom      = "full This game has as many watchers as it can take."
	notPlayed    = "nobody Nobody is playing this game now."
	sentAway     = "away The players have voted you out of watching this game."
	notPlayer    = "player You play in this game, so you can't watch it."
	hadSeat      = "seated You have had a seat in this game, so you can't watch it."
	notEntered   = "password Give the game's password in the lobby first."
	notThere     = "gone This game is not here any more."
	notNow       = "updated The game was updated. Load the page again."
)

func (r *room) watchers() int { return int(r.watched.Load()) }

// (r.mu held)
func (r *room) countWatchers() { r.watched.Store(int32(len(r.watching))) }

func (r *room) joinWatcher(g *guest) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.ended {
		return false
	}
	if why := r.watchable(g); why != "" {
		g.refused = true // (what it still says is not listened to, and the link stays until it has heard why)
		g.order("unwatchable " + why)
		g.out.last()
		return true // (they are told; the link ends after it)
	}
	if r.watching == nil {
		r.watching = map[int]*guest{}
	}
	for _, o := range r.watching { // (the same account once: a page opened again takes over)
		if o.account == g.account {
			r.unwatch(o, "")
			o.end()
		}
	}
	if len(r.watching) >= watchersMost {
		g.refused = true
		g.order("unwatchable " + notRoom)
		g.out.last()
		return true
	}
	for g.seat = firstWatcher; r.watching[g.seat] != nil; g.seat++ {
	}
	g.channels, g.heard = map[uint32]*pair{}, time.Now()
	g.reaches, g.often = newLimiter(5, time.Second), newLimiter(200, 10*time.Millisecond)
	r.watching[g.seat] = g
	if r.onWatch != nil {
		r.onWatch(g.account)
	}
	r.countWatchers()
	r.tellWatchers()
	return true
}

// Why this watcher may not watch ("": they may). (r.mu held)
func (r *room) watchable(g *guest) string {
	s := r.game.Settings
	switch {
	case !s.Watch:
		return notWatchable
	case s.Secret || s.Referee:
		return notHidden
	case s.Through:
		return notThrough
	case slices.Contains(r.away, g.account):
		return sentAway
	}
	return ""
}

func (r *room) leaveWatcher(g *guest) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.unwatch(g, "")
}

// (r.mu held; why "": nothing to tell)
func (r *room) unwatch(g *guest, why string) {
	if r.watching[g.seat] != g {
		return
	}
	delete(r.watching, g.seat)
	delete(r.kicks, g.seat)
	for _, p := range g.channels {
		r.part(p)
	}
	if why != "" {
		g.refused = true
		g.order("unwatchable " + why)
		g.out.last()
	}
	r.countWatchers()
	r.tellWatchers()
}

// The host's game is not one watchers can be linked to any more (another hosts, or nobody): their links to it end, and each
// asks again ("reach") when it is told who hosts. (r.mu held)
func (r *room) unhost() {
	r.watches = false
	for _, g := range r.watching {
		for _, p := range g.channels {
			r.part(p)
		}
		g.order("watch again")
	}
}

// Whom the host can show the game to, linked directly. (r.mu held)
func (r *room) openWatchers() {
	host := r.here[r.host]
	if host == nil || !r.up {
		return
	}
	for _, g := range r.watching {
		if !g.wants || !g.reaches.take("") {
			continue
		}
		g.wants = false
		if !r.watches || host.program() || !host.wantsDirect() { // (a referee's program is no browser; a host who chose no direct links has none)
			g.order("unwatchable " + notByHost)
			continue
		}
		for _, p := range g.channels {
			r.part(p)
		}
		p := &pair{host: host, player: g, atHost: host.number(), atPlayer: g.number()}
		host.channels[p.atHost], g.channels[p.atPlayer] = p, p
		host.out.put(kindOpened, p.atHost, fmt.Appendf(nil, "watch %d %s", g.seat, g.name))
		g.out.put(kindOpened, p.atPlayer, nil)
		p.tried = true // (links.go: the signals of a pair are passed on only then)
		host.order(fmt.Sprintf("direct %d 0 %s", p.atHost, r.stun))
		g.order(fmt.Sprintf("direct %d 1 %s", p.atPlayer, r.stun))
	}
}

// What a watcher's page says. False: the link ends. (r.mu held)
func (r *room) heardWatcher(g *guest, kind byte, channel uint32, data []byte) bool {
	if !g.often.take("") {
		return false
	}
	switch kind {
	case kindOrder:
		word, rest, _ := strings.Cut(string(data), " ")
		switch word {
		case "beat":
		case "stand": // ("stand none": what every page says first)
			if rest != "none" {
				return false
			}
		case "reach":
			g.wants = true
			r.openWatchers()
		case "signal":
			number, words, _ := strings.Cut(rest, " ")
			n, err := strconv.ParseUint(number, 10, 32)
			if err != nil || len(words) > 8<<10 {
				return false
			}
			if p := g.channels[uint32(n)]; p != nil {
				if p.signals++; p.signals > 100 {
					return false
				}
				p.host.out.from(g, kindOrder, 0, fmt.Appendf(nil, "signal %d %s", p.atHost, words))
			}
		case "indirect":
			if n, err := strconv.ParseUint(rest, 10, 32); err == nil && g.channels[uint32(n)] != nil {
				r.part(g.channels[uint32(n)])
				g.order("unwatchable " + notDirect)
			}
		case "leave":
			r.unwatch(g, "")
			g.end()
		default:
			return false
		}
	case kindSwitch: // (the direct link is made: from now on the two talk without this server)
		if p := g.channels[channel]; p != nil && len(data) == 0 {
			p.host.out.from(g, kindSwitch, p.atHost, nil)
		}
	case kindClosed:
		if p := g.channels[channel]; p != nil {
			r.part(p)
		}
	default: // (game data above all: a watcher's never goes through here)
		return false
	}
	return true
}

// The host's word that its direct link to a watcher could not be made. (r.mu held)
func (r *room) watcherIndirect(p *pair) {
	r.part(p)
	p.player.order("unwatchable " + notDirect)
}

// Those who play vote a watcher away: more than half of them, and the watcher is gone for this game. (r.mu held)
func (r *room) kick(voter *guest, seat int) {
	w := r.watching[seat]
	if w == nil || voter.stands != "playing" && voter.stands != "hosting" && voter.seat != refereeSeat {
		return
	}
	if r.kicks == nil {
		r.kicks = map[int]map[int]bool{}
	}
	if r.kicks[seat] == nil {
		r.kicks[seat] = map[int]bool{}
	}
	r.kicks[seat][voter.seat] = true
	yes, all := r.kickCount(seat)
	if 2*yes > all {
		log.Printf("game %s: watcher %d voted away", r.game.ID, seat)
		r.away = append(r.away, w.account)
		r.unwatch(w, sentAway)
		w.end()
		return
	}
	r.tellWatchers()
}

// (those who play, the host and the referee: who may vote; of them, who said yes)
func (r *room) kickCount(seat int) (yes, all int) {
	for _, g := range r.here {
		if g.stands == "playing" || g.stands == "hosting" || g.seat == refereeSeat {
			all++
			if r.kicks[seat][g.seat] {
				yes++
			}
		}
	}
	return yes, all
}

// Those who play are told who watches, and how the votes stand: "watchers <seat>:<yes>:<of>:<name> ...", <of> those who may vote. (r.mu held)
func (r *room) tellWatchers() {
	if !r.game.Settings.Watch { // (pages of games made before watchers never hear of them)
		return
	}
	said := []string{"watchers"}
	for _, seat := range slices.Sorted(func(yield func(int) bool) {
		for seat := range r.watching {
			if !yield(seat) {
				return
			}
		}
	}) {
		yes, of := r.kickCount(seat)
		said = append(said, fmt.Sprintf("%d:%d:%d:%s", seat, yes, of, strings.ReplaceAll(r.watching[seat].name, " ", "\u00a0")))
	}
	line := strings.Join(said, " ")
	if line == r.toldWatchers {
		return
	}
	r.toldWatchers = line
	r.all(line)
}

// Whether a watcher would likely be linked to whoever hosts now, for the lobby to say before they try (r.mu held).
// By what the host's page found of itself (able, links.go): a page that has no way out to the internet is seldom reached.
const (
	watchUnknown  = iota // (nobody hosts now, or the host's page has not said)
	watchLikely          // (a direct link to the host should come about)
	watchUnlikely        // (it may: the host's page found no way out by itself)
	watchNot             // (the host can't be watched: notByHost)
)

func (r *room) watchChance() {
	host := r.here[r.host]
	switch {
	case host == nil || !r.up:
		r.watchHost.Store(watchUnknown)
	case !r.watches || host.program() || !host.wantsDirect():
		r.watchHost.Store(watchNot)
	case host.able == "":
		r.watchHost.Store(watchUnknown)
	case !r.can(host):
		r.watchHost.Store(watchUnlikely)
	default:
		r.watchHost.Store(watchLikely)
	}
}

func watchChanceOf(r *room) string { // (g.mu held)
	if r == nil {
		return ""
	}
	return [...]string{"", "likely", "unlikely", "no"}[r.watchHost.Load()]
}

// A watcher's page.
// Why this account can't watch this game now ("": it may), before any link: what the lobby asks first, and the link's own check.
func (s *server) watchRefusal(g *game, u *account) string {
	room := g.playing()
	switch mine, _ := s.games.place(g, u.ID); {
	case !s.games.entered(g, u):
		return notEntered
	case mine >= 0 || same(s.games.judge(g), u.ID): // (who plays sees the game as a player)
		return notPlayer
	case s.games.hasSeated(g, u.ID): // (and who has played it since it began)
		return hadSeat
	case !g.Settings.Watch:
		return notWatchable
	case room == nil || room.count() == 0: // (a watcher alone does not open a game)
		return notPlayed
	}
	return ""
}

func (s *server) watch(w http.ResponseWriter, r *http.Request, u *account) {
	if !s.plays.take(u.ID) { // (the page tries again by itself)
		fail(w, http.StatusTooManyRequests, "Too many links. Wait a minute.")
		return
	}
	g := s.games.get(r.PathValue("id"))
	edition, _ := strconv.Atoi(r.URL.Query().Get("edition"))
	why := notThere
	if g != nil {
		why = s.watchRefusal(g, u)
		if why == "" && edition != s.games.edition(g) {
			why = notNow
		}
	}
	room := (*room)(nil)
	if why == "" {
		if room = g.playing(); room == nil { // (it ended just now)
			why = notPlayed
		}
	}
	if why != "" { // (said on the link: a browser can't read why a link was not made, and the page would wait for ever)
		if socket, no := websocket.Accept(w, r, &websocket.AcceptOptions{Subprotocols: []string{keyWord}, OriginPatterns: s.pages}); no == nil {
			defer socket.CloseNow()
			late, done := context.WithTimeout(context.Background(), 10*time.Second)
			defer done()
			o := newOutbox()
			o.put(kindOrder, 0, []byte("unwatchable "+why))
			socket.Write(late, websocket.MessageBinary, o.take())
			socket.Close(websocket.StatusNormalClosure, "")
		}
		return
	}
	socket, err := websocket.Accept(w, r, &websocket.AcceptOptions{Subprotocols: []string{keyWord}, OriginPatterns: s.pages})
	if err != nil {
		return
	}
	defer socket.CloseNow()
	socket.SetReadLimit(64 << 10) // (a watcher says little: signals, and beats)
	ctx, cancel := context.WithCancel(context.Background())
	room.serve(ctx, cancel, socket, &guest{watcher: true, account: u.ID, name: u.Name}, func() bool {
		mine, _ := s.games.place(g, u.ID)
		return mine < 0 && !s.accounts.blocked(u.ID) && !s.games.hasSeated(g, u.ID)
	})
}

// (who has watched the game since it began takes no seat in it: games.sit)
func (a *games) watches(g *game, account string) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if !slices.ContainsFunc(g.watched, func(who string) bool { return same(who, account) }) {
		g.watched = append(g.watched, account)
	}
}

func (a *games) hasSeated(g *game, account string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	return slices.ContainsFunc(g.seated, func(who string) bool { return same(who, account) })
}
