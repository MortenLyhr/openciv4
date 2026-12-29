package main

import (
	"cmp"
	"fmt"
	"log"
	"slices"
	"strconv"
	"strings"
	"time"
)

// Direct links between a player's page and the host's (WebRTC), which each of the two has to have chosen: with one, the two pages
// see each other's internet address. A page says its player's choice with its link (?direct=1 or 0) and again when it changes
// ("direct 0|1"). A page before 0.11.0 says nothing, which means yes, as it did then; a referee's program says nothing either, and
// for the referee's seat that means no: it is no browser. A game made with Settings.Through has none at all.
//
// The server never tells two pages to look for a way, nor passes their words about it, unless both said yes.

const (
	failsMost  = 1                // a link between two seats that did not come about, or broke, is not tried again (as before 0.11.0); a new host, or the tick set anew, is another matter
	pingsEvery = 5 * time.Second  // the players' pings to the server are told anew so often, for the statistics
	askAfter   = 20 * time.Second // the host's game is up for so long before another host is suggested
	pingWorse  = 30 * time.Millisecond
	codeDirect = "d"
)

func (g *guest) says() bool { return g.direct != "" } // (a page that knows of all this)

func (g *guest) program() bool { return g.seat == refereeSeat && g.direct == "" }

func (g *guest) wantsDirect() bool {
	if g.direct != "" {
		return g.direct == "1"
	}
	return g.seat != refereeSeat
}

// (a page that found a way out; without a helper to ask, its own network is all there is)
func (r *room) can(g *guest) bool { return g.able == "2" || g.able == "1" && r.stun == "" }

// The two are told to look for a direct way, if they may. (r.mu held)
func (r *room) offer(p *pair) {
	if p.tried || r.game.Settings.Through || !p.host.wantsDirect() || !p.player.wantsDirect() || r.fails[[2]int{p.host.seat, p.player.seat}] >= failsMost {
		return
	}
	p.tried, p.failed = true, false
	p.host.order(fmt.Sprintf("direct %d 0 %s", p.atHost, r.stun))
	p.player.order(fmt.Sprintf("direct %d 1 %s", p.atPlayer, r.stun))
}

// No direct way between these two, or it broke: both pages say so, which counts once.
func (r *room) failed(p *pair) {
	if p == nil || !p.tried || p.failed {
		return
	}
	p.failed, p.direct = true, false
	r.fails[[2]int{p.host.seat, p.player.seat}]++
}

// A player's choice, changed in the game. Yes: tried at once, on the links there are, and anew where it failed before. No: their page
// ends its direct links by itself, and the game goes on through here.
func (r *room) chose(g *guest, direct string) {
	if g.direct == direct {
		return
	}
	g.direct = direct
	if direct != "1" {
		return
	}
	for _, p := range g.channels {
		delete(r.fails, [2]int{p.host.seat, p.player.seat})
		if !p.direct {
			p.tried = false
			r.offer(p)
		}
	}
}

// How a seat is linked to the host, for the players' statistics: d direct, t being tried, b blocked (tried in vain), o their own
// choice, h the host's choice, g the game's setting, p a program (no browser), w not linked yet. The host: H and its choice.
func (r *room) how(host, g *guest) string {
	if g == host {
		switch {
		case g.program():
			return "Hp"
		case g.wantsDirect():
			return "H1"
		}
		return "H0"
	}
	var p *pair
	for _, one := range g.channels {
		if one.player == g && one.host == host {
			p = one
		}
	}
	switch {
	case r.game.Settings.Through:
		return "g"
	case g.program() || host.program():
		return "p"
	case !g.wantsDirect():
		return "o"
	case !host.wantsDirect():
		return "h"
	case p == nil:
		return "w"
	case p.direct:
		return codeDirect
	case p.failed || r.fails[[2]int{host.seat, g.seat}] >= failsMost:
		return "b"
	case p.tried:
		return "t"
	}
	return "w"
}

// What the pages are told of each other's links, when it has changed: "links <seat>:<how>:<ms to the server>:<able> ...". Never
// an address. Then, once for a host: whether another player would be the better host. (r.mu held; called with look.)
func (r *room) links(now time.Time) {
	host := r.here[r.host]
	if host == nil || !r.up || r.ended {
		return
	}
	seats := slices.Sorted(func(yield func(int) bool) {
		for seat := range r.here {
			if !yield(seat) {
				return
			}
		}
	})
	words, state := []string{"links"}, ""
	for _, seat := range seats {
		g := r.here[seat]
		able := g.able
		if able == "" {
			able = "-"
		}
		how := r.how(host, g)
		words = append(words, fmt.Sprintf("%d:%s:%d:%s", seat, how, g.ping.Milliseconds(), able))
		state += fmt.Sprintf("%d:%s:%s ", seat, how, able)
	}
	// (how they are linked: at once; the pings alone: now and then)
	if line := strings.Join(words, " "); line != r.said && (state != r.saidState || now.Sub(r.saidAt) >= pingsEvery) {
		r.said, r.saidState, r.saidAt = line, state, now
		for _, g := range r.here {
			if g.says() {
				g.order(line)
			}
		}
	}
	r.suggest(now, host)
}

// The host cannot be linked directly, and two or more of the others could link with each other: they are asked, once for this
// host, whether one of them should host. The server only asks. The vote is the game's own (HostVote.h), and nothing changes
// without it. Never where only a referee may host.
//
// Who "could": the server does not let two players try a link to find out, as that shows them each other's address before
// anybody has voted. It goes by what each page found by itself (able) and by the links that were tried with this host.
func (r *room) suggest(now time.Time, host *guest) {
	if r.asked[host.seat] || r.game.Settings.Referee || r.game.Settings.Through || host.seat == refereeSeat || now.Sub(r.upAt) < askAfter {
		return
	}
	tried, could := 0, []*guest{}
	for seat, g := range r.here {
		if seat == host.seat || seat == refereeSeat || g.stands != "playing" {
			continue
		}
		switch r.how(host, g) {
		case codeDirect, "t", "w": // (the host can, or it is not known yet)
			return
		case "b":
			tried++
		}
		if g.says() && g.wantsDirect() && r.can(g) && r.fails[[2]int{g.seat, g.seat}] == 0 {
			could = append(could, g)
		}
	}
	if host.wantsDirect() && host.able != "0" && tried == 0 || len(could) < 2 {
		return
	}
	best := slices.MinFunc(could, func(a, b *guest) int { return cmp.Or(cmp.Compare(a.ping, b.ping), cmp.Compare(a.seat, b.seat)) })
	if best.ping > host.ping+pingWorse { // (their own line is worse: no gain)
		return
	}
	r.asked[host.seat] = true
	if host.wantsDirect() {
		r.fails[[2]int{host.seat, host.seat}] = 1 // (as a host it could not be linked: never suggested itself)
	}
	slices.SortFunc(could, func(a, b *guest) int { return cmp.Compare(a.seat, b.seat) })
	seats := []string{}
	for _, g := range could {
		seats = append(seats, strconv.Itoa(g.seat))
	}
	line := fmt.Sprintf("suggest %d %s", best.seat, strings.Join(seats, ","))
	log.Printf("game %s: seat %d hosts without direct links, the players are asked about seat %d (%d could be linked directly)", r.game.ID, host.seat, best.seat, len(could))
	for _, g := range r.here {
		if g.says() && g.stands != "none" && g.seat != refereeSeat {
			g.order(line)
		}
	}
}
