package main

import (
	"bytes"
	"errors"
	"log"
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"
)

// What a game is played with. The page of who made it says what fits (tools/wasm/servers.js); the server has no version of its own.
type marks struct {
	Rules, Version   string
	ModSum, ModLabel string
	ModCore          bool
}

// The state a game was updated from, kept so that it can go back: its save lies beside the game's own.
type before struct {
	marks
	Turn int // the turn its save begins (-1: not known)
	At   time.Time
}

// (a link lost without a word may be back in a moment: until then its player is still in the game)
const lostWait = time.Minute

var beforeFile = regexp.MustCompile(`^before-[0-9]{1,6}\.CivBeyondSwordSave$`)

func (s *settings) marks() marks { return marks{s.Rules, s.Version, s.ModSum, s.ModLabel, s.ModCore} }

func (s *settings) mark(m marks) {
	s.Rules, s.Version, s.ModSum, s.ModLabel, s.ModCore = m.Rules, m.Version, m.ModSum, m.ModLabel, m.ModCore
}

func (m marks) fit() bool {
	s := settings{}
	s.mark(m)
	return m.Rules != "" && m.Version != "" && modSum.MatchString(m.Rules) && versionNumber.MatchString(m.Version) && s.modFits()
}

// (a game made before games knew their versions had none)
func (b *before) asKept() bool {
	s := settings{}
	s.mark(b.marks)
	return modSum.MatchString(b.Rules) && versionNumber.MatchString(b.Version) && s.modFits()
}

// (named by how often the game was updated: the one before is there until all is done)
func (a *games) before(g *game, edition int) string {
	return filepath.Join(a.folder(g), "before-"+strconv.Itoa(edition)+".CivBeyondSwordSave")
}

// How often the game was updated. A page says it when it comes to play: one that has the game as it was before is turned away.
func (a *games) edition(g *game) int {
	a.mu.Lock()
	defer a.mu.Unlock()
	return g.Settings.Edition
}

func (a *games) empty(g *game) error { // (a.starting held)
	if time.Since(a.began) < lostWait && isSave(a.saved(g)) {
		return errors.New("The server has just started, and the game's players may come back. Try again in a minute.")
	}
	r := g.playing()
	if r == nil {
		return nil
	}
	r.mu.Lock()
	defer r.mu.Unlock()
	if r.count() > 0 {
		return errors.New("Somebody is in the game. It can be updated when nobody is.")
	}
	if time.Since(r.lost) < lostWait {
		return errors.New("A player's connection has just broken, and they may come back. Try again in a minute.")
	}
	return nil
}

// The game is played with another version from now on. Nobody is in it; whoever comes first goes on from its last save with that version.
// The save of now is kept. When something fails, the game is as it was.
func (a *games) update(g *game, to marks) error {
	if !to.fit() {
		return errors.New("This version of the game cannot be used here.")
	}
	return a.exchange(g, func(now settings, save []byte) (settings, []byte, *before, error) {
		if from := now.marks(); from.Rules == to.Rules && from.ModSum == to.ModSum {
			return now, nil, nil, errors.New("The game is played with this version already.")
		}
		kept := &before{now.marks(), a.newestTurn(g), time.Now().UTC()}
		if now.Before != nil { // (not played since the last update: what it was before that is what it can go back to)
			if old, err := os.ReadFile(a.before(g, now.Edition)); err == nil && bytes.Equal(old, save) {
				kept = now.Before
			}
		}
		now.mark(to)
		return now, save, kept, nil
	})
}

// Back to the version and the save of before the last update. What it is now is kept in their place, so nothing is lost either way.
func (a *games) goBack(g *game) error {
	turn := 0
	err := a.exchange(g, func(now settings, save []byte) (settings, []byte, *before, error) {
		if now.Before == nil {
			return now, nil, nil, errors.New("There is no save of before an update.")
		}
		file := a.before(g, now.Edition)
		if !isSave(file) {
			return now, nil, nil, errors.New("The save of before the update is not there any more.")
		}
		old, err := os.ReadFile(file)
		if err != nil {
			log.Print(err)
			return now, nil, nil, errors.New("The save of before the update cannot be read.")
		}
		kept := &before{now.marks(), a.newestTurn(g), time.Now().UTC()}
		turn = now.Before.Turn
		now.mark(now.Before.marks)
		return now, old, kept, nil
	})
	if err == nil {
		for _, later := range a.turnSaves(g) { // (of the other version's game)
			if later > turn {
				os.Remove(a.turnSave(g, later))
			}
		}
		g.mu.Lock()
		g.status = nil
		g.mu.Unlock()
	}
	return err
}

func (a *games) newestTurn(g *game) int {
	if all := a.turnSaves(g); len(all) > 0 {
		return all[len(all)-1]
	}
	return -1
}

// `to` says what the game is to be, the save it goes on from, and what is to be kept of now.
func (a *games) exchange(g *game, to func(now settings, save []byte) (settings, []byte, *before, error)) error {
	a.starting.Lock() // (nobody comes in meanwhile)
	defer a.starting.Unlock()
	if a.leaving.Load() {
		return errors.New("The server is being updated. Try again in a moment.")
	}
	if a.get(g.ID) != g {
		return errors.New("This game is not here any more.")
	}
	if err := a.empty(g); err != nil {
		return err
	}
	failed := func(err error) error {
		log.Printf("game %s could not be updated: %v", g.ID, err)
		return errors.New("The game could not be updated, and is as it was.")
	}
	var save []byte
	if file := a.saved(g); isSave(file) {
		b, err := os.ReadFile(file)
		if err != nil {
			return failed(err)
		}
		save = b
	} else if _, err := os.Lstat(file); err == nil {
		return failed(errors.New("its save is no save"))
	}
	a.mu.Lock()
	was := g.Settings
	a.mu.Unlock()
	now, on, kept, err := to(was, save)
	if err != nil {
		return err
	}
	now.Edition, now.Before = was.Edition+1, nil
	if len(save) > 0 { // (without one there is nothing to go back to: the game begins with the version it has then)
		now.Before = kept
		if err := written(a.before(g, now.Edition), save); err != nil {
			os.Remove(a.before(g, now.Edition))
			return failed(err)
		}
		if !bytes.Equal(on, save) {
			if err := written(a.saved(g), on); err != nil {
				os.Remove(a.before(g, now.Edition))
				return failed(err)
			}
		}
	}
	g.stop(false) // (a referee who waits alone comes again, and learns the version)
	set := func(s settings) {
		g.mu.Lock()
		g.Settings = s
		g.mu.Unlock()
	}
	a.mu.Lock()
	set(now)
	if err = a.store.game(g); err != nil {
		set(was)
	}
	a.mu.Unlock()
	if err != nil {
		if len(save) > 0 && !bytes.Equal(on, save) {
			err = errors.Join(err, written(a.saved(g), save))
		}
		os.Remove(a.before(g, now.Edition))
		return failed(err)
	}
	for _, name := range a.beforeFiles(g.ID) {
		if file := filepath.Join(a.folder(g), name); file != a.before(g, now.Edition) {
			os.Remove(file)
		}
	}
	log.Printf("game %s: from %s to %s", g.ID, was.Version, now.Version)
	return nil
}

func (a *games) beforeFiles(id string) []string {
	return beforeFiles(filepath.Join(a.data, "games", id))
}

func beforeFiles(folder string) []string {
	files, _ := os.ReadDir(folder)
	all := []string{}
	for _, f := range files {
		if beforeFile.MatchString(f.Name()) {
			all = append(all, f.Name())
		}
	}
	return all
}

// What a page hears that has the game as it was before an update: said as it loads, and the end of a game that still runs in it.
func (r refusal) pieces() []byte {
	o := newOutbox()
	o.put(kindOrder, 0, []byte("refused "+strings.ReplaceAll(string(r), "\n", " ")))
	o.put(kindOrder, 0, []byte("end"))
	return o.take()
}

type refusal string

var errUpdated = errors.New(string(updated))

const updated = refusal("This game was updated. Load the page again and open the game from the games list.")
