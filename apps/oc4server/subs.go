package main

import (
	"context"
	"errors"
	"fmt"
	"log"
	"net/http"
	"slices"
	"strconv"
	"strings"
	"time"

	"github.com/coder/websocket"
)

// Substitute referees (docs/spectator-plan.md). A game with a referee can have up to two people who stand by to take the referee's place.
// They follow the referee's rules (referee.go): nobody who has a seat or has had one since the game began, and in a hidden game only
// once whoever made it has accepted them; then they are in game.Knew, and never play in it. While they stand by they see nothing of
// the game: their page keeps a link here and waits. When the referee's page has been gone for a minute, the players vote: one of the
// substitutes who stand by becomes the referee, or they wait for the referee. More than half of those who play decides. The new referee's
// page starts again as the referee's, and hosts from the save of the turn's start, as any new referee does.

const (
	subsMost         = 2
	refereeVoteAfter = time.Minute // (time for the referee's page to be loaded again)
)

type substitute struct{ Account, Name string }

func (a *games) substitutes(g *game, player, name string) error {
	name = strings.Join(strings.Fields(name), " ")
	if name == "" || name != fitName(name) {
		return errors.New("Your name: up to 20 letters, digits, spaces and - _ . '")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	at := slices.IndexFunc(g.Subs, func(s substitute) bool { return same(s.Account, player) })
	switch {
	case !g.Settings.Referee:
		return errors.New("This game has no referee.")
	case g.seatOf(player) >= 0:
		return errors.New("You play in this game. Leave your seat first.")
	case slices.Contains(g.Played, player):
		return errors.New("You have had a seat in this game, so you cannot be its referee.")
	case g.Judge != "" && same(g.Judge, player):
		return errors.New("You are this game's referee.")
	case at < 0 && len(g.Subs) >= subsMost:
		return errors.New("This game has as many substitute referees as it can take.")
	case slices.ContainsFunc(g.Subs, func(s substitute) bool { return !same(s.Account, player) && strings.EqualFold(s.Name, name) }):
		return errors.New("Another substitute referee here has that name.") // (whoever made the game accepts, and frees, by the name shown)
	}
	if at >= 0 {
		g.Subs[at].Name = name
	} else {
		g.Subs = append(g.Subs, substitute{player, name})
	}
	a.keep(g)
	return nil
}

// (they leave the place, or whoever made the game frees it; by name, as the lobby shows it)
func (a *games) unsubstitutes(g *game, player, name string, runs bool) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	n := len(g.Subs)
	g.Subs = slices.DeleteFunc(g.Subs, func(s substitute) bool { return same(s.Account, player) || runs && s.Name == name })
	if len(g.Subs) == n {
		return false
	}
	a.keep(g)
	return true
}

func (a *games) acceptSub(g *game, name string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	at := slices.IndexFunc(g.Subs, func(s substitute) bool { return s.Name == name })
	if at < 0 {
		return false
	}
	a.accepts(g, g.Subs[at].Account)
	return true
}

func (a *games) subsOf(g *game) []substitute {
	a.mu.Lock()
	defer a.mu.Unlock()
	return slices.Clone(g.Subs)
}

// (those the players may choose: of a hidden game, only whom its maker has accepted)
func (a *games) subsReady(g *game) []substitute {
	a.mu.Lock()
	defer a.mu.Unlock()
	return slices.DeleteFunc(slices.Clone(g.Subs), func(s substitute) bool { return !g.accepted(s.Account) })
}

const notAcceptedSub = "Who made this game has not accepted you as a substitute referee yet."

// The substitute is the referee now; who was is not any more. (Only one who may be given the game.)
func (a *games) promote(g *game, account string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	at := slices.IndexFunc(g.Subs, func(s substitute) bool { return same(s.Account, account) })
	if at < 0 || !g.accepted(account) {
		return false
	}
	g.Judge, g.JudgeName, g.Referee = g.Subs[at].Account, g.Subs[at].Name, ""
	g.Subs = slices.Delete(g.Subs, at, at+1)
	a.accepts(g, account)
	a.keep(g)
	return true
}

// ---------------------------------------------------------------- in the room

func (r *room) joinStandby(g *guest) bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.ended {
		return false
	}
	if before := r.standing[g.account]; before != nil { // (the page opened once more takes over)
		before.end()
	}
	if r.standing == nil {
		r.standing = map[string]*guest{}
	}
	g.often, g.heard = newLimiter(20, time.Second), time.Now()
	r.standing[g.account] = g
	r.stood()
	r.toldSubs = nil
	r.substitute(time.Now())
	return true
}

func (r *room) leaveStandby(g *guest) {
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.standing[g.account] == g {
		delete(r.standing, g.account)
		r.stood()
		for seat, who := range r.subVotes {
			if who == g.account {
				delete(r.subVotes, seat)
			}
		}
		r.substitute(time.Now())
	}
}

func (r *room) heardStandby(g *guest, kind byte, data []byte) bool {
	if !g.often.take("") || kind != kindOrder {
		return false
	}
	switch word, rest, _ := strings.Cut(string(data), " "); word {
	case "beat":
	case "stand":
		return rest == "none"
	case "leave":
		g.end()
	default:
		return false
	}
	return true
}

// The referee's page is gone (r.mu held): from now on, the clock to the players' vote.
func (r *room) refereeGone(now time.Time) {
	if r.refGone.IsZero() {
		r.refGone = now
	}
}

// The referee is here again, or a new one: no vote.
func (r *room) refereeBack() {
	told := r.toldSubs != nil || r.promoted != ""
	r.refGone, r.subVotes, r.promoted = time.Time{}, nil, ""
	if told {
		r.toldSubs = nil
		for _, g := range r.here {
			g.order("substitutes")
		}
	}
}

// Each second while the referee is away, and at each change (r.mu held). Each player is told how it stands:
// "substitutes <seconds to the vote> <votes needed> <mine> wait:<votes> <n>:<votes>:<name> ...", <n> the place in line,
// <mine> what this player chose ("wait", a place, or "-"). Then "substitutes" alone once nothing is to be chosen.
func (r *room) substitute(now time.Time) {
	if !r.game.Settings.Referee || r.refGone.IsZero() || r.subs == nil {
		return
	}
	playing := []*guest{}
	for seat, g := range r.here {
		if seat < len(r.game.Seats) && g.stands == "playing" {
			playing = append(playing, g)
		}
	}
	type standing struct {
		place int
		substitute
	}
	ready := []standing{}
	for i, s := range r.subs() {
		if r.standing[s.Account] != nil {
			ready = append(ready, standing{i + 1, s})
		}
	}
	if r.promoted != "" || len(ready) == 0 || len(playing) == 0 {
		if r.promoted == "" && r.toldSubs != nil {
			r.toldSubs = nil
			for _, g := range r.here {
				g.order("substitutes")
			}
		}
		return
	}
	left := max(0, refereeVoteAfter-now.Sub(r.refGone))
	if r.subVotes == nil {
		r.subVotes = map[int]string{}
	}
	count := map[string]int{}
	for seat, who := range r.subVotes {
		if g := r.here[seat]; g != nil && g.stands == "playing" {
			count[who]++
		}
	}
	if left == 0 {
		for _, s := range ready {
			if 2*count[s.Account] > len(playing) && r.promote(s.Account) {
				log.Printf("game %s: substitute referee %d is the referee now", r.game.ID, s.place)
				r.promoted = s.Name
				w := r.standing[s.Account]
				delete(r.standing, s.Account)
				r.stood()
				w.refused = true // (what its page still says, as it goes on as the referee's, is not listened to)
				w.order("referee")
				w.out.last()
				for _, g := range r.here {
					g.order("substituted " + strings.ReplaceAll(s.Name, " ", "\u00a0"))
				}
				r.toldSubs = nil
				return
			}
		}
	}
	said := fmt.Sprintf("%d %d", int((left+time.Second-1)/time.Second), len(playing)/2+1)
	rest := fmt.Sprintf(" wait:%d", count["wait"])
	for _, s := range ready {
		rest += fmt.Sprintf(" %d:%d:%s", s.place, count[s.Account], strings.ReplaceAll(s.Name, " ", "\u00a0"))
	}
	if r.toldSubs == nil {
		r.toldSubs = map[int]string{}
	}
	for _, g := range playing {
		mine := "-"
		if who, voted := r.subVotes[g.seat]; voted && who == "wait" {
			mine = "wait"
		} else if voted {
			for _, s := range ready {
				if s.Account == who {
					mine = strconv.Itoa(s.place)
				}
			}
		}
		line := "substitutes " + said + " " + mine + rest
		if r.toldSubs[g.seat] != line {
			r.toldSubs[g.seat] = line
			g.order(line)
		}
	}
}

// A player's vote: "substitute wait", or "substitute <place>" for one who stands by.
func (r *room) subVote(g *guest, rest string) bool {
	if g.stands != "playing" || r.refGone.IsZero() || r.subs == nil {
		return true // (a vote said late is no fault)
	}
	if r.subVotes == nil {
		r.subVotes = map[int]string{}
	}
	if rest == "wait" {
		r.subVotes[g.seat] = "wait"
	} else if place, err := strconv.Atoi(rest); err == nil {
		subs := r.subs()
		if place < 1 || place > len(subs) || r.standing[subs[place-1].Account] == nil {
			return true
		}
		r.subVotes[g.seat] = subs[place-1].Account
	} else {
		return false
	}
	r.substitute(time.Now())
	return true
}

// ---------------------------------------------------------------- the link of one who stands by

func (s *server) standby(w http.ResponseWriter, r *http.Request, u *account) {
	g := s.games.get(r.PathValue("id"))
	if g == nil || !s.games.entered(g, u) {
		fail(w, http.StatusForbidden, "Give the game's password in the lobby first.")
		return
	}
	if !s.plays.take(u.ID) {
		fail(w, http.StatusTooManyRequests, "Too many links. Wait a minute.")
		return
	}
	theirs := func() bool {
		return slices.ContainsFunc(s.games.subsOf(g), func(x substitute) bool { return same(x.Account, u.ID) }) && !s.accounts.blocked(u.ID)
	}
	if !theirs() {
		fail(w, http.StatusForbidden, "You are not a substitute referee of this game.")
		return
	}
	edition, _ := strconv.Atoi(r.URL.Query().Get("edition"))
	room := g.playing()
	switch {
	case edition != s.games.edition(g):
		fail(w, http.StatusConflict, "The game was updated. Load the page again.")
		return
	case room == nil || room.count() == 0: // (standing by for nobody)
		fail(w, http.StatusConflict, "Nobody is playing this game now.")
		return
	}
	socket, err := websocket.Accept(w, r, &websocket.AcceptOptions{Subprotocols: []string{keyWord}, OriginPatterns: s.pages})
	if err != nil {
		return
	}
	defer socket.CloseNow()
	socket.SetReadLimit(4 << 10) // (beats, and nothing more)
	ctx, cancel := context.WithCancel(context.Background())
	room.serve(ctx, cancel, socket, &guest{standby: true, account: u.ID, name: u.Name}, theirs)
}

func (s *server) substituteWays(mux *http.ServeMux, player func(func(http.ResponseWriter, *http.Request, *account, *game, request)) http.HandlerFunc) {
	mux.HandleFunc("POST /api/v1/games/{id}/substitute/sit", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if err := s.games.substitutes(g, u.ID, in.Name); err != nil {
			fail(w, http.StatusConflict, err.Error())
			return
		}
		s.accounts.called(u.ID, strings.Join(strings.Fields(in.Name), " "))
		g.restand()
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/substitute/stand", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if !s.games.unsubstitutes(g, u.ID, in.Name, g.runs(u)) {
			fail(w, http.StatusForbidden, "You are not a substitute referee of this game.")
			return
		}
		g.restand()
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/substitute/accept", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if !g.runs(u) {
			fail(w, http.StatusForbidden, "Only who made the game can do this.")
		} else if !s.games.acceptSub(g, in.Name) {
			fail(w, http.StatusConflict, "Somebody else is in that place now.")
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("GET /api/v1/standby/{id}", s.signed(s.standby))
	// (asked before the page goes to stand by: what keeps it from it is said here, where it can be read)
	mux.HandleFunc("POST /api/v1/games/{id}/standby", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		mine := slices.ContainsFunc(s.games.subsOf(g), func(x substitute) bool { return same(x.Account, u.ID) })
		ready := slices.ContainsFunc(s.games.subsReady(g), func(x substitute) bool { return same(x.Account, u.ID) })
		if room := g.playing(); !mine {
			fail(w, http.StatusForbidden, "You are not a substitute referee of this game.")
		} else if !ready {
			fail(w, http.StatusForbidden, notAcceptedSub)
		} else if room == nil || room.count() == 0 {
			fail(w, http.StatusConflict, "Nobody is playing this game now.")
		} else {
			answer(w, true)
		}
	}))
}

// (who stands by has changed: a page that is no substitute any more is let go, and the players are told anew)
func (g *game) restand() {
	r := g.playing()
	if r == nil {
		return
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.subs != nil {
		subs := r.subs()
		for account, w := range r.standing {
			if !slices.ContainsFunc(subs, func(s substitute) bool { return s.Account == account }) {
				delete(r.standing, account)
				w.order("refused You are not a substitute referee of this game any more.")
				w.out.last()
			}
		}
		r.stood()
	}
	r.substitute(time.Now())
}

// (for the lobby: who stands in line, and who of them is at the game now. a.mu and g.mu held)
func subsShown(g *game, u *account) []map[string]any {
	out := []map[string]any{}
	standing := map[string]bool{}
	if g.room != nil {
		if now := g.room.standingNow.Load(); now != nil {
			standing = *now
		}
	}
	for _, s := range g.Subs {
		out = append(out, map[string]any{"name": s.Name, "mine": same(s.Account, u.ID), "accepted": g.accepted(s.Account), "here": standing[s.Account]})
	}
	return out
}

// (who stands by, for the lobby to read without r.mu; r.mu held)
func (r *room) stood() {
	now := map[string]bool{}
	for account := range r.standing {
		now[account] = true
	}
	r.standingNow.Store(&now)
}
