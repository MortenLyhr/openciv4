package main

import (
	"encoding/json"
	"log"
	"os"
	"path/filepath"
	"sync"
	"time"
)

// A server that stops to be started again (an update) writes down who hosted which game, and the server that comes reads it
// once. The pages bring the same back by themselves ("stand hosting 3"), so nothing depends on this file: with it the count of
// hosts goes on where it was also if the host does not come back, and a game that was choosing a host goes on choosing at once.
// A server that fell over leaves none, and one of an earlier version neither reads nor writes it.
type handover struct {
	Host    int    // whose it was to host (-1: nobody's, a host was being chosen)
	Hosting uint32 // the count of hosts
}

type handovers struct {
	mu  sync.Mutex
	all map[string]handover
}

func (h *handovers) take(game string) (handover, bool) {
	h.mu.Lock()
	defer h.mu.Unlock()
	was, is := h.all[game]
	delete(h.all, game)
	return was, is
}

const handoverLasts = 3 * time.Minute // (older than this, the pages have long gone on by themselves)

func (a *games) handoverFile() string { return filepath.Join(a.data, "handover.json") }

// Said to every page that is in a game.
func (a *games) say(line string) {
	for _, r := range a.rooms() {
		r.mu.Lock()
		r.all(line)
		r.mu.Unlock()
	}
}

// Whether a host's save is on its way here.
func (a *games) savesComing() bool {
	for _, r := range a.rooms() {
		r.mu.Lock()
		on := false
		for _, g := range r.here {
			on = on || g.keeps && g.size > 0
		}
		r.mu.Unlock()
		if on {
			return true
		}
	}
	return false
}

func (a *games) handOver() {
	out := struct {
		At    time.Time
		Rooms map[string]handover
	}{time.Now(), map[string]handover{}}
	for _, r := range a.rooms() {
		r.mu.Lock()
		if r.hosting > 0 && len(r.here) > 0 && !r.ended {
			out.Rooms[r.game.ID] = handover{r.host, r.hosting}
		}
		r.mu.Unlock()
	}
	if len(out.Rooms) == 0 {
		os.Remove(a.handoverFile())
		return
	}
	b, _ := json.Marshal(out)
	if err := written(a.handoverFile(), b); err != nil {
		log.Print(err)
	}
}

// Read once, as the server starts.
func (a *games) resume() {
	b, err := os.ReadFile(a.handoverFile())
	if err != nil {
		return
	}
	os.Remove(a.handoverFile())
	var in struct {
		At    time.Time
		Rooms map[string]handover
	}
	if len(b) > 1<<20 || json.Unmarshal(b, &in) != nil || time.Since(in.At) > handoverLasts || time.Since(in.At) < -time.Minute {
		return
	}
	a.handed.mu.Lock()
	defer a.handed.mu.Unlock()
	a.handed.all = map[string]handover{}
	for id, was := range in.Rooms {
		if g := a.get(id); g != nil && was.Hosting > 0 && was.Host >= -1 && (was.Host < len(g.Seats) || was.Host == refereeSeat) {
			a.handed.all[id] = was
		}
	}
	if len(a.handed.all) > 0 {
		log.Printf("%d games were being played when the server before this one stopped: their pages link again by themselves", len(a.handed.all))
	}
}
