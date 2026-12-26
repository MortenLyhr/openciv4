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
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unicode"
)

type settings struct {
	Name, Password, Mod, Map, Size, Speed, Difficulty string
	Seats, Civs                                       int  // (people, and civilizations in all: the rest are the computer's)
	Timer                                             int  // the turns' time limit, of the mod's timers (-1: none)
	Wait                                              int  // minutes a missing player is awaited (0: until they are back)
	Hidden                                            bool // (not in the list: only for who has the link)
}

type seat struct {
	Owner       string // the player's account; empty: nobody's
	Name        string
	Civ, Leader string // chosen before the game starts (empty: by chance)
}

// What the game itself is, under games.mu; how its program runs, under its own.
type game struct {
	ID         string
	Settings   settings // (without the password)
	Started    bool     // (its world is made: from then on the leaders are what they are)
	Seats      []seat
	Maker      string   // the account that made it: may start it, free seats, end it
	In         []string // the accounts that gave the password
	Salt, Hash []byte   // the password's (none: open to all)
	Seed       int

	mu     sync.Mutex
	wrong  []time.Time
	waking sync.Mutex // (one start at a time)
	run    *running
	status json.RawMessage
	used   time.Time
	links  map[int]context.CancelFunc // the players' links, by their seat
}

type running struct {
	input   io.Closer    // (closed: the game saves itself and stops)
	order   func(string) // one line of the lobby's
	connect func() (io.ReadWriteCloser, error)
	kill    func()
	ready   chan struct{}
	ended   chan struct{}
	heard   time.Time // (games.mu's game: when it last said how it is)
}

type games struct {
	data, civ4 string
	engine     engine
	mods       atomic.Pointer[[]*mod] // (none until the server has the rules)
	idle       time.Duration
	most, each int // games that may run at once, and that one account may have made

	mu  sync.Mutex
	all []*game
}

func openGames(data string, engine engine, civ4 string, idle time.Duration, most, each int) (*games, error) {
	a := &games{data: data, engine: engine, civ4: civ4, idle: idle, most: most, each: each}
	b, err := os.ReadFile(a.file())
	if err == nil {
		if err = json.Unmarshal(b, &a.all); err != nil {
			// (another version's list: put aside, the saves stay where they are)
			log.Printf("the list of games cannot be read, kept as %s.old: %v", a.file(), err)
			a.all = nil
			err = os.Rename(a.file(), a.file()+".old")
		}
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

func (a *games) setMods(mods []*mod) { a.mods.Store(&mods) }

func (a *games) allMods() []*mod {
	if mods := a.mods.Load(); mods != nil {
		return *mods
	}
	return []*mod{}
}

func (a *games) mod(name string) *mod {
	for _, m := range a.allMods() {
		if m.Name == name {
			return m
		}
	}
	return nil
}

func (a *games) create(in settings, maker *account) (*game, error) {
	in.Name = strings.TrimSpace(in.Name)
	m := a.mod(in.Mod)
	switch {
	case in.Name == "" || len(in.Name) > 60:
		return nil, errors.New("Give the game a name of up to 60 letters.")
	case m == nil:
		return nil, errors.New("This server does not have that mod.")
	case in.Seats < 1 || in.Seats > 18:
		return nil, errors.New("A game has 1 to 18 players.")
	case in.Civs < max(2, in.Seats) || in.Civs > 18:
		return nil, errors.New("A game has at least 2 civilizations, one for each player, and at most 18.")
	case !slices.Contains(m.Lists.Maps, in.Map) || !has(m.Lists.Sizes, in.Size) || !has(m.Lists.Speeds, in.Speed) || !has(m.Lists.Difficulties, in.Difficulty):
		return nil, errors.New("Choose the map and the rest from the lists.")
	case in.Timer < -1 || in.Timer >= len(m.Lists.Timers) || in.Wait < 0 || in.Wait > 24*60:
		return nil, errors.New("Choose the times from the lists.")
	}
	var seed [2]byte
	rand.Read(seed[:])
	g := &game{ID: random()[:10], Maker: maker.ID, Seats: make([]seat, in.Seats), Seed: 1 + int(seed[0])<<8 | int(seed[1]), used: time.Now()}
	if in.Password != "" {
		g.Salt = []byte(random())
		g.Hash = hashed(in.Password, g.Salt)
	}
	in.Password = ""
	g.Settings = in
	a.mu.Lock()
	defer a.mu.Unlock()
	if len(a.all) >= 200 {
		return nil, errors.New("This server has 200 games. End one first.")
	}
	made := 0
	for _, o := range a.all {
		if o.Maker == maker.ID {
			made++
		}
	}
	if made >= a.each && !maker.Admin {
		return nil, fmt.Errorf("You have %d games here, the most one player may make. End one first.", made)
	}
	a.all = append(a.all, g)
	a.keep()
	return g, nil
}

// A player takes a seat, or changes what they are called or play there. One seat a player in a game.
func (a *games) sit(g *game, player string, number int, name, civ, leader string) error {
	name = strings.Join(strings.Fields(name), " ")
	if name == "" || name != fitName(name) {
		return errors.New("Your name: up to 20 letters, digits, spaces and - _ . '")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	if number < 0 || number >= len(g.Seats) {
		return errors.New("There is no such seat.")
	}
	mine := g.seatOf(player)
	if g.Seats[number].Owner != "" && number != mine {
		return errors.New("Somebody else has just taken this seat.")
	}
	for i, s := range g.Seats {
		if i != number && i != mine && strings.EqualFold(s.Name, name) {
			return errors.New("Another player here has that name.")
		}
		if !g.Started && i != number && i != mine && civ != "" && s.Civ == civ {
			return errors.New("Another player has chosen that civilization.")
		}
	}
	if g.Started {
		if mine >= 0 && mine != number {
			return errors.New("The game has started: leave your seat first.")
		}
		civ, leader = g.Seats[number].Civ, g.Seats[number].Leader
	} else if (civ != "" || leader != "") && !a.mod(g.Settings.Mod).leads(leader, civ) {
		return errors.New("Choose a leader from the list.")
	}
	if mine >= 0 {
		g.Seats[mine] = seat{}
	}
	g.Seats[number] = seat{Owner: player, Name: name, Civ: civ, Leader: leader}
	a.keep()
	return nil
}

// A seat given up, or taken away by the host: the computer plays it on until somebody takes it.
func (a *games) stand(g *game, number int) {
	a.mu.Lock()
	if number < 0 || number >= len(g.Seats) || g.Seats[number].Owner == "" {
		a.mu.Unlock()
		return
	}
	g.Seats[number].Owner, g.Seats[number].Name = "", ""
	if !g.Started {
		g.Seats[number] = seat{}
	}
	a.keep()
	a.mu.Unlock()
	g.mu.Lock()
	defer g.mu.Unlock()
	if end := g.links[number]; end != nil {
		end()
	}
	if g.run != nil {
		g.run.order("vacant " + strconv.Itoa(number))
	}
}

// The game starts when the host says so, or when a player wants to play and every seat is taken.
func (a *games) begin(g *game, host bool) error {
	a.mu.Lock()
	defer a.mu.Unlock()
	if g.Started {
		return nil
	}
	free := 0
	for _, s := range g.Seats {
		if s.Owner == "" {
			free++
		}
	}
	if free == len(g.Seats) || free > 0 && !host {
		return errors.New("The game starts when every seat is taken, or when the host starts it.")
	}
	g.Started = true
	a.keep()
	return nil
}

// (what a name in a game may be made of)
func fitName(name string) string {
	fit := strings.Map(func(r rune) rune {
		if unicode.IsLetter(r) || unicode.IsDigit(r) || strings.ContainsRune(" -_.'", r) {
			return r
		}
		return -1
	}, name)
	if letters := []rune(strings.Join(strings.Fields(fit), " ")); len(letters) > 20 {
		return strings.TrimSpace(string(letters[:20]))
	} else {
		return string(letters)
	}
}

// Whose game it is: who made it, and the server's administrators.
func (g *game) runs(u *account) bool { return u != nil && (u.Admin || u.ID == g.Maker) }

func (a *games) entered(g *game, u *account) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	return g.runs(u) || u != nil && (g.Hash == nil || slices.Contains(g.In, u.ID))
}

func (a *games) letIn(g *game, u *account) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if g.Hash != nil && !slices.Contains(g.In, u.ID) {
		g.In = append(g.In, u.ID)
		a.keep()
	}
}

// Somebody blocked is out of every game at once; their seats stay theirs until who runs the game frees them.
func (a *games) cut(player string) {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, g := range a.all {
		if number := g.seatOf(player); number >= 0 {
			g.mu.Lock()
			if end := g.links[number]; end != nil {
				end()
			}
			g.mu.Unlock()
		}
	}
}

func (g *game) seatOf(player string) int { // (games.mu held)
	if player != "" {
		for i, s := range g.Seats {
			if same(s.Owner, player) {
				return i
			}
		}
	}
	return -1
}

func (a *games) place(g *game, player string) (int, seat) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if i := g.seatOf(player); i >= 0 {
		return i, g.Seats[i]
	}
	return -1, seat{}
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
		g.run.order("end")
	}
	g.mu.Unlock()
	g.stop()
}

func (a *games) list(u *account, asked string) []map[string]any {
	a.mu.Lock()
	defer a.mu.Unlock()
	out := []map[string]any{}
	for _, g := range a.all {
		mine := -1
		if u != nil {
			mine = g.seatOf(u.ID)
		}
		in := mine >= 0 || g.runs(u) || u != nil && slices.Contains(g.In, u.ID)
		if g.Settings.Hidden && !in && asked != g.ID {
			continue
		}
		seats := []map[string]any{}
		for i, s := range g.Seats {
			name := s.Name
			if u == nil { // (players' names are for players)
				name = ""
			}
			seats = append(seats, map[string]any{"name": name, "civ": s.Civ, "leader": s.Leader, "taken": s.Owner != "", "mine": i == mine})
		}
		g.mu.Lock()
		out = append(out, map[string]any{"id": g.ID, "settings": g.Settings, "started": g.Started, "seats": seats, "runs": g.runs(u),
			"made": u != nil && u.ID == g.Maker, "locked": g.Hash != nil && !in, "running": g.run != nil, "status": g.status})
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
	port := 0
	if !a.engine.wasm() {
		free, err := net.Listen("tcp", "127.0.0.1:0")
		if err != nil {
			return nil, err
		}
		port = free.Addr().(*net.TCPAddr).Port
		free.Close()
	}
	a.mu.Lock()
	of, seats, seed := g.Settings, slices.Clone(g.Seats), g.Seed
	a.mu.Unlock()
	m := a.mod(of.Mod)
	if m == nil {
		return nil, fmt.Errorf("the mod %q is not here any more", of.Mod)
	}
	saved := a.engine.in(folder, "game.CivBeyondSwordSave")
	args := []string{"--serve", strconv.Itoa(port), saved, "--humans", strconv.Itoa(len(seats)), "--away", strconv.Itoa(of.Wait), "50",
		"--turn-timer", strconv.Itoa(of.Timer)}
	vacant := []string{}
	for i, s := range seats {
		if s.Owner == "" {
			vacant = append(vacant, strconv.Itoa(i))
		}
	}
	if len(vacant) > 0 {
		args = append(args, "--vacant", strings.Join(vacant, ","))
	}
	if _, err := os.Stat(a.saved(g)); err == nil {
		args = append(args, "--load", saved)
	} else {
		args = append(args, "--map", of.Map, "--size", strings.TrimPrefix(of.Size, "WORLDSIZE_"), "--speed", strings.TrimPrefix(of.Speed, "GAMESPEED_"),
			"--difficulty", strings.TrimPrefix(of.Difficulty, "HANDICAP_"), "--players", strconv.Itoa(of.Civs), "--seed", strconv.Itoa(seed))
		for i, s := range seats {
			args = append(args, "--slot", fmt.Sprintf("%d=human:%s:%s", i, s.Civ, s.Leader))
		}
	}
	out, err := os.OpenFile(filepath.Join(folder, "log.txt"), os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o600)
	if err != nil {
		return nil, err
	}
	c := a.engine.command(a.civ4, m, folder, args...)
	if a.engine.wasm() {
		c.Env = append(c.Env, "OC4_DOOR=0,1")
	}
	in, err := c.StdinPipe()
	if err != nil {
		return nil, err
	}
	said, err := c.StdoutPipe()
	if err != nil {
		return nil, err
	}
	run := &running{input: in, ready: make(chan struct{}), ended: make(chan struct{}), heard: time.Now()}
	lines := said
	if a.engine.wasm() {
		if lines, err = c.StderrPipe(); err != nil {
			return nil, err
		}
	} else {
		c.Stderr = out
	}
	if err := c.Start(); err != nil {
		return nil, err
	}
	run.kill = func() { c.Process.Kill() }
	var link *door
	if a.engine.wasm() {
		link = openDoor(in, said)
		run.order, run.connect = link.order, link.connect
	} else {
		run.order = func(line string) { io.WriteString(in, line+"\n") }
		run.connect = func() (io.ReadWriteCloser, error) {
			return net.DialTimeout("tcp", "127.0.0.1:"+strconv.Itoa(port), 5*time.Second)
		}
	}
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
				run.heard = time.Now()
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
		if link != nil {
			<-link.over
		}
		err := c.Wait()
		log.Printf("game %s ended: %v", g.ID, err)
		g.mu.Lock()
		g.run = nil
		g.mu.Unlock()
		close(run.ended)
	}()
	log.Printf("game %s started", g.ID)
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
		if g.run != nil && time.Since(g.run.heard) > 4*time.Minute { // (a late turn takes seconds)
			log.Printf("game %s hangs and is ended; it goes on from its last turn", g.ID)
			g.run.kill()
		}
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
	run.input.Close()
	select {
	case <-run.ended:
	case <-time.After(30 * time.Second):
		log.Printf("game %s does not end by itself", g.ID)
		run.kill()
		<-run.ended
	}
}

func (g *game) connect() (io.ReadWriteCloser, error) {
	g.mu.Lock()
	run := g.run
	g.mu.Unlock()
	if run == nil {
		return nil, errors.New("the game has ended")
	}
	return run.connect()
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
