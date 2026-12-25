package main

import (
	"bufio"
	"context"
	"crypto/pbkdf2"
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"time"
)

// (the game's own names: PublicMaps, CIV4WorldInfo.xml, CIV4GameSpeedInfo.xml)
var (
	maps   = []string{"Continents", "Pangaea", "Archipelago", "Fractal", "Terra", "Inland_Sea", "Lakes", "Great_Plains", "Highlands", "Shuffle"}
	sizes  = []string{"DUEL", "TINY", "SMALL", "STANDARD", "LARGE", "HUGE"}
	speeds = []string{"QUICK", "NORMAL", "EPIC", "MARATHON"}
)

type settings struct {
	Name, Password, Map, Size, Speed string
	Seats                            int
	Hidden                           bool // (not in the list: only for who has the link)
}

type game struct {
	ID, Name, Map, Size, Speed string
	Seats                      int
	Hidden                     bool
	Ticket                     string // what a player who gave the password has
	Salt, Hash                 []byte // the password's (none: open to all)
	Seed                       int

	mu     sync.Mutex
	wrong  []time.Time
	waking sync.Mutex // (one start at a time)
	run    *running
	status json.RawMessage
	used   time.Time
}

type running struct {
	port  int
	in    io.WriteCloser
	ready chan struct{}
	ended chan struct{}
}

type games struct {
	data, program, civ4 string
	idle                time.Duration
	most                int

	mu  sync.Mutex
	all []*game
}

func openGames(data, program, civ4 string, idle time.Duration, most int) (*games, error) {
	a := &games{data: data, program: program, civ4: civ4, idle: idle, most: most}
	b, err := os.ReadFile(a.file())
	if err == nil {
		err = json.Unmarshal(b, &a.all)
	} else if errors.Is(err, os.ErrNotExist) {
		err = nil
	}
	go func() {
		for range time.Tick(15 * time.Second) {
			a.putAway()
		}
	}()
	return a, err
}

func (a *games) file() string          { return filepath.Join(a.data, "games.json") }
func (a *games) folder(g *game) string { return filepath.Join(a.data, "games", g.ID) }
func (a *games) saved(g *game) string  { return filepath.Join(a.folder(g), "game.CivBeyondSwordSave") }

func (a *games) keep() { // (a.mu held)
	b, _ := json.MarshalIndent(a.all, "", "\t")
	if err := os.WriteFile(a.file()+".part", b, 0o600); err == nil {
		err = os.Rename(a.file()+".part", a.file())
		if err != nil {
			log.Print(err)
		}
	}
}

func (a *games) create(in settings) (*game, error) {
	in.Name = strings.TrimSpace(in.Name)
	switch {
	case in.Name == "" || len(in.Name) > 60:
		return nil, errors.New("Give the game a name of up to 60 letters.")
	case in.Seats < 1 || in.Seats > 18:
		return nil, errors.New("A game has 1 to 18 players.")
	case !slices.Contains(maps, in.Map) || !slices.Contains(sizes, in.Size) || !slices.Contains(speeds, in.Speed):
		return nil, errors.New("Choose a map, a size and a speed from the lists.")
	}
	var seed [2]byte
	rand.Read(seed[:])
	g := &game{ID: random()[:10], Name: in.Name, Map: in.Map, Size: in.Size, Speed: in.Speed, Seats: in.Seats, Hidden: in.Hidden, Ticket: random(),
		Seed: 1 + int(seed[0])<<8 | int(seed[1]), used: time.Now()}
	if in.Password != "" {
		g.Salt = []byte(random())
		g.Hash = hashed(in.Password, g.Salt)
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	if len(a.all) >= 200 {
		return nil, errors.New("This server has 200 games. End one first.")
	}
	a.all = append(a.all, g)
	a.keep()
	return g, nil
}

func (a *games) get(id string) *game {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, g := range a.all {
		if g.ID == id {
			return g
		}
	}
	return nil
}

// A game ended for good leaves the list; its folder, with the save, stays.
func (a *games) remove(g *game) {
	a.mu.Lock()
	a.all = slices.DeleteFunc(a.all, func(o *game) bool { return o == g })
	a.keep()
	a.mu.Unlock()
	g.mu.Lock()
	if g.run != nil {
		io.WriteString(g.run.in, "end\n")
	}
	g.mu.Unlock()
	g.stop()
}

func (a *games) list(r *http.Request, host bool) []map[string]any {
	a.mu.Lock()
	defer a.mu.Unlock()
	out := []map[string]any{}
	for _, g := range a.all {
		if g.Hidden && !host && !g.entered(r) && r.URL.Query().Get("game") != g.ID {
			continue
		}
		g.mu.Lock()
		out = append(out, map[string]any{"id": g.ID, "name": g.Name, "map": g.Map, "size": g.Size, "speed": g.Speed, "seats": g.Seats,
			"hidden": g.Hidden, "locked": g.Hash != nil && !host && !g.entered(r), "running": g.run != nil, "status": g.status})
		g.mu.Unlock()
	}
	return out
}

// The game's program started, if it is not running: a new game, or from its save.
func (a *games) wake(ctx context.Context, g *game) error {
	g.waking.Lock()
	defer g.waking.Unlock()
	g.mu.Lock()
	run := g.run
	g.used = time.Now()
	g.mu.Unlock()
	if run == nil {
		count := 0
		a.mu.Lock()
		for _, o := range a.all {
			o.mu.Lock()
			if o.run != nil {
				count++
			}
			o.mu.Unlock()
		}
		a.mu.Unlock()
		if count >= a.most {
			return fmt.Errorf("%d games are running, the most this server may. Try again later.", count)
		}
		var err error
		if run, err = a.start(g); err != nil {
			log.Printf("%s: %v", g.ID, err)
			return errors.New("The game could not be started.")
		}
	}
	select {
	case <-run.ready:
		return nil
	case <-run.ended:
		return errors.New("The game could not be started.")
	case <-ctx.Done():
		return ctx.Err()
	case <-time.After(3 * time.Minute):
		return errors.New("The game takes too long to start.")
	}
}

func (a *games) start(g *game) (*running, error) {
	folder := a.folder(g)
	if err := os.MkdirAll(folder, 0o700); err != nil {
		return nil, err
	}
	free, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return nil, err
	}
	port := free.Addr().(*net.TCPAddr).Port
	free.Close()
	args := []string{"--civ4", a.civ4, "--serve", strconv.Itoa(port), a.saved(g), "--humans", strconv.Itoa(g.Seats)}
	if _, err := os.Stat(a.saved(g)); err == nil {
		args = append(args, "--load", a.saved(g))
	} else {
		args = append(args, "--map", g.Map, "--size", g.Size, "--speed", g.Speed, "--seed", strconv.Itoa(g.Seed))
	}
	out, err := os.OpenFile(filepath.Join(folder, "log.txt"), os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o600)
	if err != nil {
		return nil, err
	}
	c := exec.Command(a.program, args...)
	c.Env = append(os.Environ(), "OC4_DOCUMENTS="+filepath.Join(folder, "documents"), "OC4_UNLOCKED=1", "SDL_MAC_BACKGROUND_APP=1")
	c.Stderr = out
	in, err := c.StdinPipe()
	if err != nil {
		return nil, err
	}
	lines, err := c.StdoutPipe()
	if err != nil {
		return nil, err
	}
	if err := c.Start(); err != nil {
		return nil, err
	}
	run := &running{port: port, in: in, ready: make(chan struct{}), ended: make(chan struct{})}
	g.mu.Lock()
	g.run = run
	g.mu.Unlock()
	go func() {
		defer out.Close()
		ready := false
		scan := bufio.NewScanner(lines)
		scan.Buffer(nil, 1<<20)
		for scan.Scan() {
			line := scan.Text()
			if status, is := strings.CutPrefix(line, "server-status "); is && json.Valid([]byte(status)) {
				g.mu.Lock()
				g.status = json.RawMessage(status)
				g.mu.Unlock()
				continue
			}
			fmt.Fprintln(out, line)
			if !ready && strings.HasPrefix(line, "server: ready") {
				ready = true
				close(run.ready)
			}
		}
		io.Copy(io.Discard, lines)
		err := c.Wait()
		log.Printf("game %s ended: %v", g.ID, err)
		g.mu.Lock()
		g.run = nil
		g.mu.Unlock()
		close(run.ended)
	}()
	log.Printf("game %s started on port %d", g.ID, port)
	return run, nil
}

// Games nobody has been in for a while: saved, and started again for the next who comes.
func (a *games) putAway() {
	a.mu.Lock()
	all := slices.Clone(a.all)
	a.mu.Unlock()
	for _, g := range all {
		g.mu.Lock()
		var s struct{ Seats []struct{ State string } }
		json.Unmarshal(g.status, &s)
		for _, seat := range s.Seats {
			if seat.State == "here" && g.run != nil {
				g.used = time.Now()
			}
		}
		away := g.run != nil && time.Since(g.used) > a.idle
		g.mu.Unlock()
		if away {
			g.stop()
		}
	}
}

func (a *games) close() {
	a.mu.Lock()
	defer a.mu.Unlock()
	var all sync.WaitGroup
	for _, g := range a.all {
		all.Go(g.stop)
	}
	all.Wait()
}

// (the game saves itself once its input ends)
func (g *game) stop() {
	g.mu.Lock()
	run := g.run
	g.mu.Unlock()
	if run == nil {
		return
	}
	run.in.Close()
	select {
	case <-run.ended:
	case <-time.After(30 * time.Second):
		log.Printf("game %s does not end", g.ID)
	}
}

func (g *game) address() string {
	g.mu.Lock()
	defer g.mu.Unlock()
	if g.run == nil {
		return ""
	}
	return "127.0.0.1:" + strconv.Itoa(g.run.port)
}

func (g *game) entered(r *http.Request) bool {
	c, err := r.Cookie("oc4-game-" + g.ID)
	return err == nil && same(c.Value, g.Ticket)
}

// (ten wrong ones a minute, whoever they are from: behind a tunnel all come from the same address)
func (g *game) password(given string) (ok, wait bool) {
	if g.Hash == nil {
		return true, false
	}
	g.mu.Lock()
	g.wrong = slices.DeleteFunc(g.wrong, func(t time.Time) bool { return time.Since(t) > time.Minute })
	if len(g.wrong) >= 10 {
		g.mu.Unlock()
		return false, true
	}
	g.wrong = append(g.wrong, time.Now()) // (counted before it is looked at: many at once are no way round)
	g.mu.Unlock()
	if subtle.ConstantTimeCompare(hashed(given, g.Salt), g.Hash) != 1 {
		return false, false
	}
	g.mu.Lock()
	g.wrong = nil
	g.mu.Unlock()
	return true, false
}

func hashed(password string, salt []byte) []byte {
	b, err := pbkdf2.Key(sha256.New, password, salt, 300000, 32)
	if err != nil {
		panic(err)
	}
	return b
}

func random() string { return rand.Text() }

func same(a, b string) bool { return subtle.ConstantTimeCompare([]byte(a), []byte(b)) == 1 }
