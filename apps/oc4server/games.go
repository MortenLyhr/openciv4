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
	"io/fs"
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
	Made       time.Time

	mu     sync.Mutex
	waking sync.Mutex // (one start at a time)
	run    *running
	status *status
	used   time.Time
	links  map[int]context.CancelFunc // the players' links, by their seat
}

// What the game says about itself.
type status struct {
	Turn   int  `json:"turn"`
	Paused bool `json:"paused"`
	Over   bool `json:"over"`
	Seats  []struct {
		Seat   int    `json:"seat"`
		Score  int    `json:"score"`
		Civ    string `json:"civ"`
		Leader string `json:"leader"`
		State  string `json:"state"`
	} `json:"seats"`
}

func (s *status) anyone() bool {
	if s != nil {
		for _, p := range s.Seats {
			if p.State == "here" {
				return true
			}
		}
	}
	return false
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
	most       int // games that may run at once
	store      *store
	limits     func(account string) (made, running int)

	starting sync.Mutex // (one at a time: a game started, or ended, or all of them exchanged)

	mu  sync.Mutex
	all []*game
}

func openGames(data string, engine engine, civ4 string, idle time.Duration, most int, store *store, all []*game, limits func(string) (int, int)) *games {
	a := &games{data: data, engine: engine, civ4: civ4, idle: idle, most: most, store: store, all: all, limits: limits}
	go func() {
		for range time.Tick(15 * time.Second) {
			a.putAway()
		}
	}()
	return a
}

func (a *games) folder(g *game) string { return filepath.Join(a.data, "games", g.ID) }
func (a *games) saved(g *game) string  { return filepath.Join(a.folder(g), "game.CivBeyondSwordSave") }

func (a *games) keep(g *game) { // (a.mu held)
	if !slices.Contains(a.all, g) { // (deleted meanwhile)
		return
	}
	if err := a.store.game(g); err != nil {
		log.Print(err)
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
	case in.Name == "" || len([]rune(in.Name)) > 60 || strings.ContainsFunc(in.Name, unicode.IsControl):
		return nil, errors.New("Give the game a name of up to 60 letters.")
	case len(in.Password) > 100:
		return nil, errors.New("A password has up to 100 letters.")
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
	g := &game{ID: random()[:10], Maker: maker.ID, Seats: make([]seat, in.Seats), Seed: 1 + int(seed[0])<<8 | int(seed[1]), Made: time.Now(), used: time.Now()}
	password := in.Password
	in.Password = ""
	g.Settings = in
	most, _ := a.limits(maker.ID)
	room := func() error { // (a.mu held)
		if len(a.all) >= 200 {
			return errors.New("This server has 200 games, the most it takes.")
		}
		made := 0
		for _, o := range a.all {
			if o.Maker == maker.ID {
				made++
			}
		}
		if most > 0 && made >= most {
			return fmt.Errorf("You have %d games here, the most you may have. Delete one first.", made)
		}
		return nil
	}
	a.mu.Lock()
	err := room()
	a.mu.Unlock()
	if err != nil {
		return nil, err
	}
	if password != "" { // (takes a while: only once there is room, and nobody waits for it)
		g.Salt = []byte(random())
		g.Hash = hashed(password, g.Salt)
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	if err := room(); err != nil {
		return nil, err
	}
	a.all = append(a.all, g)
	a.keep(g)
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
	a.keep(g)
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
	a.keep(g)
	a.mu.Unlock()
	g.mu.Lock()
	run := g.run
	if end := g.links[number]; end != nil {
		end()
	}
	g.mu.Unlock()
	if run != nil { // (outside: a game that does not listen holds up nobody)
		run.order("vacant " + strconv.Itoa(number))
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
	a.keep(g)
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
		a.keep(g)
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

// A game ended for good is gone with its save.
func (a *games) remove(g *game) {
	a.starting.Lock()
	defer a.starting.Unlock()
	a.mu.Lock()
	here := slices.Contains(a.all, g)
	a.all = slices.DeleteFunc(a.all, func(o *game) bool { return o == g })
	a.mu.Unlock()
	if !here {
		return
	}
	if err := a.store.drop(g.ID); err != nil {
		log.Print(err)
	}
	g.mu.Lock()
	run := g.run
	g.mu.Unlock()
	if run != nil {
		run.order("end")
	}
	g.stop()
	if err := os.RemoveAll(a.folder(g)); err != nil {
		log.Print(err)
	}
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
		var err error
		if run, err = a.startIn(g); err != nil {
			return err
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

// A game started where there is room: for its maker, and on the server. A game nobody is in makes room for it.
func (a *games) startIn(g *game) (*running, error) {
	a.starting.Lock()
	defer a.starting.Unlock()
	_, each := a.limits(g.Maker)
	for {
		count, theirs := 0, 0
		var free, freeTheirs *game // (the one longest empty)
		longest := func(now, o *game) *game {
			if !o.empty() || now != nil && now.used.Before(o.used) {
				return now
			}
			return o
		}
		a.mu.Lock()
		if !slices.Contains(a.all, g) {
			a.mu.Unlock()
			return nil, errors.New("This game is not here any more.")
		}
		for _, o := range a.all {
			o.mu.Lock()
			if o.run != nil {
				count++
				free = longest(free, o)
				if o.Maker == g.Maker {
					theirs++
					freeTheirs = longest(freeTheirs, o)
				}
			}
			o.mu.Unlock()
		}
		a.mu.Unlock()
		full := each > 0 && theirs >= each
		if full {
			free = freeTheirs
		}
		if !full && count < a.most {
			break
		} else if free != nil {
			free.stop()
		} else if full {
			return nil, errors.New("Another game of the player who made this one is being played. Only so many of theirs may run at once.")
		} else {
			return nil, fmt.Errorf("%d games are being played, the most this server can take. Try again later.", count)
		}
	}
	run, err := a.start(g)
	if err != nil {
		log.Printf("%s: %v", g.ID, err)
		return nil, errors.New("The game could not be started.")
	}
	return run, nil
}

// Nobody is in it, nor on their way (g.mu held).
func (g *game) empty() bool { return !g.status.anyone() && time.Since(g.used) > time.Minute }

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
	out, err := os.OpenFile(filepath.Join(folder, "log.txt"), os.O_CREATE|os.O_WRONLY|appending(filepath.Join(folder, "log.txt")), 0o600)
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
	gentle(c.Process.Pid)
	var link *door
	if a.engine.wasm() {
		link = openDoor(in, said, run.kill)
		run.order, run.connect = link.order, link.connect
	} else {
		run.order = func(line string) {
			defer time.AfterFunc(doorSlow, run.kill).Stop()
			io.WriteString(in, line+"\n")
		}
		run.connect = func() (io.ReadWriteCloser, error) {
			return net.DialTimeout("tcp", "127.0.0.1:"+strconv.Itoa(port), 5*time.Second)
		}
	}
	g.mu.Lock()
	g.run = run
	g.mu.Unlock()
	go func() {
		defer out.Close()
		ready, written := false, 0
		scan := bufio.NewScanner(lines)
		scan.Buffer(nil, 1<<20)
		for scan.Scan() {
			line := scan.Text()
			if text, is := strings.CutPrefix(line, "server-status "); is && len(text) < 16<<10 {
				var now status
				if json.Unmarshal([]byte(text), &now) == nil && len(now.Seats) <= 18 {
					g.mu.Lock()
					g.status = &now
					run.heard = time.Now()
					g.mu.Unlock()
				}
				continue
			}
			if written += len(line); written < 4<<20 { // (a game gone wrong does not fill the disk)
				fmt.Fprintln(out, line)
			}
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
		if g.run != nil && g.status.anyone() {
			g.used = time.Now()
		}
		away := g.run != nil && time.Since(g.used) > a.idle
		if g.run != nil && time.Since(g.run.heard) > 4*time.Minute { // (a late turn takes seconds)
			log.Printf("game %s hangs and is ended; it goes on from its last turn", g.ID)
			g.run.kill()
		}
		run := g.run
		g.mu.Unlock()
		if run != nil {
			if bytes, files := sizeOf(a.folder(g), 1000); bytes > 100<<20 || files >= 1000 { // (a save has about one MB)
				log.Printf("game %s fills the disk and is ended", g.ID)
				a.starting.Lock()
				run.kill()
				<-run.ended
				tidy(a.folder(g))
				a.starting.Unlock()
				continue
			}
		}
		if away {
			a.starting.Lock()
			g.stop()
			a.starting.Unlock()
		}
	}
}

func sizeOf(folder string, most int) (size int64, files int) {
	filepath.WalkDir(folder, func(_ string, d fs.DirEntry, err error) error {
		if files++; files >= most {
			return fs.SkipAll
		}
		if err == nil && d.Type().IsRegular() {
			if about, err := d.Info(); err == nil {
				size += about.Size()
			}
		}
		return nil
	})
	return size, files
}

// The files of a game that are kept with the server's: its save, and which player had which key.
var saveFiles = []string{"game.CivBeyondSwordSave", "game.CivBeyondSwordSave.players"}

// (a game taken over may have put anything there)
func isSave(file string) bool {
	about, err := os.Lstat(file)
	return err == nil && about.Mode().IsRegular() && about.Size() <= saveMost
}

// Nothing stays in a game's folder but its save.
func tidy(folder string) {
	all, _ := os.ReadDir(folder)
	for _, f := range all {
		if at := filepath.Join(folder, f.Name()); !slices.Contains(saveFiles, f.Name()) || !isSave(at) {
			os.RemoveAll(at)
		}
	}
}

// (a log grown long begins anew)
func appending(file string) int {
	if about, err := os.Stat(file); err == nil && about.Size() > 8<<20 {
		return os.O_TRUNC
	}
	return os.O_APPEND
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

func (g *game) opens(password string) bool {
	return g.Hash == nil || password != "" && len(password) <= 100 && subtle.ConstantTimeCompare(hashed(password, g.Salt), g.Hash) == 1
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
