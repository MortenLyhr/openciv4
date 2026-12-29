package main

import (
	"crypto/aes"
	"crypto/cipher"
	"crypto/rand"
	"errors"
	"log"
	"net/http"
	"slices"
	"strings"
	"time"
)

// The referee of a game: hosts it and has no seat. Somebody who has taken that place with their sign-in, with the game's page open
// (GET /api/v1/play/{id}, as a player), or a program that has the key made for it (referee.mjs). Of a hidden game the referee sees
// everything, so nobody can be both, before or after: who has been its referee cannot play in it, and who has had a seat cannot referee it.
// One person can have two accounts, though, and no list of accounts knows that. So who takes the place in a hidden game is given nothing of it until
// who made the game has accepted them; from then on they are in game.Knew.

// Somebody signed in becomes the referee.
func (a *games) judges(g *game, player, name string) error {
	name = strings.Join(strings.Fields(name), " ")
	if name == "" || name != fitName(name) {
		return errors.New("Your name: up to 20 letters, digits, spaces and - _ . '")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	switch {
	case !g.Settings.Referee:
		return errors.New("This game has no referee.")
	case g.seatOf(player) >= 0:
		return errors.New("You play in this game. Leave your seat first.")
	case slices.Contains(g.Played, player):
		return errors.New("You have had a seat in this game, so you cannot be its referee.")
	case g.Judge != "" && !same(g.Judge, player):
		return errors.New("This game has a referee.")
	}
	g.Judge, g.JudgeName = player, name
	g.Subs = slices.DeleteFunc(g.Subs, func(s substitute) bool { return same(s.Account, player) }) // (the place itself now)
	a.keep(g)
	return nil
}

// The place given up, or taken away by who runs the game. The game waits for another one.
func (a *games) unjudged(g *game) {
	a.mu.Lock()
	g.Judge, g.JudgeName, g.Referee = "", "", ""
	a.keep(g)
	a.mu.Unlock()
	g.dismiss()
}

func (g *game) dismiss() { // (whoever hosts as the referee now is out)
	if r := g.playing(); r != nil {
		r.mu.Lock()
		if o := r.here[refereeSeat]; o != nil {
			r.refuse(o, "You are not this game's referee any more.")
			r.look(time.Now())
		}
		r.mu.Unlock()
	}
}

func (a *games) judge(g *game) string {
	a.mu.Lock()
	defer a.mu.Unlock()
	return g.Judge
}

// Whether they may be given the game as it is; they are its referee.
func (a *games) knows(g *game, player string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	if !g.accepted(player) {
		return false
	}
	a.accepts(g, player)
	return true
}

func (g *game) accepted(player string) bool { // (games.mu held)
	return !g.Settings.Secret || player == g.Maker || slices.Contains(g.Knew, player)
}

func (a *games) accepts(g *game, player string) { // (games.mu held)
	if g.Settings.Secret && !slices.Contains(g.Knew, player) {
		g.Knew = append(g.Knew, player)
		a.keep(g)
	}
}

const notAccepted = "Who made this game has not accepted you as its referee yet."

// The saves of a hidden game lie here locked, with a key of the game's own (server.db): a file of the games' folder tells nobody
// who looks at it anything. That is all it is for: the key is in server.db here, so any referee can go on with the game, and so is it in an
// administrator's copy of the server (backup.go). Who runs the server can open them, and has to be trusted not to. Inside is the game's save as the game wrote it.
const lockedSave = "OC4LOCK1"

func (g *game) box() (cipher.AEAD, error) {
	block, err := aes.NewCipher(g.Lock)
	if err != nil {
		return nil, err
	}
	return cipher.NewGCM(block)
}

func (g *game) locked(save []byte) ([]byte, error) {
	if !g.Settings.Secret {
		return save, nil
	}
	box, err := g.box()
	if err != nil {
		return nil, err
	}
	once := make([]byte, box.NonceSize())
	rand.Read(once)
	return box.Seal(append([]byte(lockedSave), once...), once, save, []byte(g.ID)), nil
}

func (g *game) opened(file []byte) ([]byte, error) {
	if !g.Settings.Secret {
		return file, nil
	}
	box, err := g.box()
	if err != nil {
		return nil, err
	}
	head := len(lockedSave) + box.NonceSize()
	if len(file) < head || string(file[:len(lockedSave)]) != lockedSave {
		return nil, errors.New("this is no locked save")
	}
	return box.Open(nil, file[len(lockedSave):head], file[head:], []byte(g.ID))
}

func (s *server) refereeWays(mux *http.ServeMux, player func(func(http.ResponseWriter, *http.Request, *account, *game, request)) http.HandlerFunc) {
	mux.HandleFunc("POST /api/v1/games/{id}/referee/sit", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if err := s.games.judges(g, u.ID, in.Name); err != nil {
			fail(w, http.StatusConflict, err.Error())
			return
		}
		s.accounts.called(u.ID, strings.Join(strings.Fields(in.Name), " "))
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/referee/stand", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if !same(s.games.judge(g), u.ID) && !g.runs(u) {
			fail(w, http.StatusForbidden, "You are not this game's referee.")
			return
		}
		s.games.unjudged(g)
		answer(w, true)
	}))
	// Who made the game knows them, and that they do not play in it by another account. (By name: somebody else may have taken the place meanwhile.)
	mux.HandleFunc("POST /api/v1/games/{id}/referee/accept", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		s.games.mu.Lock()
		defer s.games.mu.Unlock()
		if !g.runs(u) {
			fail(w, http.StatusForbidden, "Only who made the game can do this.")
		} else if g.Judge == "" || g.JudgeName != in.Name {
			fail(w, http.StatusConflict, "Somebody else is in that place now.")
		} else {
			s.games.accepts(g, g.Judge)
			answer(w, true)
		}
	}))
	// The link for a program of theirs. Of a hidden game only its referee gets one: who plays in it could look at everything with it.
	mux.HandleFunc("POST /api/v1/games/{id}/referee", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		g := s.games.get(r.PathValue("id"))
		if g == nil {
			fail(w, http.StatusNotFound, "This game is not here any more.")
			return
		}
		judge := s.games.judge(g)
		theirs := judge != "" && same(judge, u.ID)
		if g.Settings.Secret && !theirs {
			fail(w, http.StatusForbidden, "Only this game's referee can do this. Take that place first.")
		} else if !theirs && !g.runs(u) {
			fail(w, http.StatusForbidden, "Only who made the game can do this.")
		} else if !s.games.knows(g, u.ID) {
			fail(w, http.StatusForbidden, notAccepted)
		} else {
			answer(w, s.address+"/#referee="+g.ID+"."+s.games.newReferee(g))
		}
	}))
}

func (s *server) playReferee(w http.ResponseWriter, r *http.Request, u *account, g *game) {
	if s.games.begin(g, false) != nil {
		fail(w, http.StatusForbidden, "The game has not started.")
		return
	}
	if !s.games.knows(g, u.ID) {
		fail(w, http.StatusForbidden, notAccepted)
		return
	}
	s.sit(w, r, g, &guest{seat: refereeSeat, name: "Referee"}, func() bool { return same(s.games.judge(g), u.ID) && !s.accounts.blocked(u.ID) })
}

// (the save the game goes on from; one that cannot be read is said, and never begun anew over)
func (a *games) unlocked(g *game, file []byte) []byte {
	save, err := g.opened(file)
	if err != nil {
		log.Printf("game %s: its save cannot be opened: %v", g.ID, err)
		return file
	}
	return save
}
