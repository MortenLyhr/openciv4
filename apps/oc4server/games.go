package main

import (
	"crypto/pbkdf2"
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"io/fs"
	"log"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unicode"
)

type settings struct {
	Name, Password, Mod, Map, Size, Speed, Difficulty string
	Seats, Civs                                       int    // (people, and civilizations in all: the rest are the computer's)
	Timer                                             int    // the turns' time limit, of the mod's timers (-1: none)
	Wait                                              int    // minutes a missing player is awaited (0: until they are back)
	Hidden                                            bool   // (not in the list: only for who has the link)
	Through                                           bool   // (all goes through the server: the players do not learn each other's address)
	Referee                                           bool   // (nobody but the referee may host)
	Secret                                            bool   // (a hidden game: the referee, which it always has, shows each player only what they may know)
	Watch                                             bool   // (others may watch it, linked directly to the host: watch.go)
	ModSum, ModLabel                                  string // (of the mod's files on the page it was made on: who joins needs the same ones; what it is called there)
	ModCore                                           bool   // (it has a game core of its own)
	// The rules' mark of the program it was made with (tools/rules-mark.cmake), and that version's number: a page starts the version that fits.
	// The mark decides, the number is for people. Both empty: made before games knew them, or on a page that does not say.
	Rules, Version string
	Edition        int     // how often it was updated to another version (update.go)
	Before         *before // what it was before the last time (none: nothing to go back to)
	// The rest of a custom game: what is not said stays as the game has it.
	Climate, Sea, Era string
	Options           map[string]bool // GAMEOPTION_..., on or off
	Victories         []string        // VICTORY_..., those that are on ("NONE": none)
	MapOptions        map[int]int     // the map script's option, its value
	StartPoints       int             // with Advanced Start
}

func (s *settings) restFits() bool {
	word := func(what, kind string) bool { return strings.HasPrefix(what, kind) && typeWord.MatchString(what) }
	for what := range s.Options {
		if !word(what, "GAMEOPTION_") {
			return false
		}
	}
	for _, what := range s.Victories {
		if what != "NONE" && !word(what, "VICTORY_") {
			return false
		}
	}
	for option, value := range s.MapOptions {
		if option < 0 || option > 100 || value < 0 || value > 1000 {
			return false
		}
	}
	return (s.Climate == "" || word(s.Climate, "CLIMATE_")) && (s.Sea == "" || word(s.Sea, "SEALEVEL_")) && (s.Era == "" || word(s.Era, "ERA_")) &&
		len(s.Options) <= 100 && len(s.Victories) <= 30 && len(s.MapOptions) <= 50 && s.StartPoints >= 0 && s.StartPoints <= 999999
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
	Referee    string   // the key of its referee's program, hashed (empty: none has been given)
	Judge      string   // the account that is its referee (none: nobody, or whoever has that key)
	JudgeName  string
	Knew       []string     // (of a hidden game: who has been accepted as its referee, and so may have seen all of it. They get no seat)
	Played     []string     // (of a hidden game: who has had a seat in it since it began. They are not its referee afterwards)
	Subs       []substitute // (subs.go: who stands by to be the referee, first first)
	Lock       []byte       // (of a hidden game: the key its saves are locked with here)
	Seed       int
	Made       time.Time
	Lists      lists // (what it can be made with, as its maker's own game says)

	// (in memory only, of a game that has begun: who has watched it, and who has had a seat in it. Who has watched takes no seat in it
	// after, and who has had a seat watches it no more: no player is to see the whole map. Forgotten when the server starts again)
	watched, seated []string

	mu     sync.Mutex
	room   *room // (none: nobody is in it)
	status *status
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

// What a player is told of it: in a hidden game no more than that the others are there.
func (s *status) to(secret bool, mine int) *status {
	if s == nil || !secret {
		return s
	}
	told := *s
	told.Seats = slices.Clone(s.Seats)
	for i := range told.Seats {
		if o := &told.Seats[i]; o.Seat != mine {
			o.Score, o.Civ, o.Leader = 0, "", ""
		}
	}
	return &told
}

type games struct {
	data   string
	began  time.Time
	most   int // games that may be played at once
	stun   string
	store  *store
	limits func(account string) (made, running int)

	disk     atomic.Int64 // what the data folder takes, looked at now and then
	leaving  atomic.Bool  // (the server stops: no new links)
	handed   handovers    // what the server before this one wrote down as it stopped
	diskMost int64

	saving   sync.Mutex // (players' own saved games: one at a time)
	starting sync.Mutex // (one at a time: a game started, or ended, or all of them exchanged)

	mu  sync.Mutex
	all []*game
}

func openGames(data string, most int, store *store, all []*game, limits func(string) (int, int)) *games {
	a := &games{data: data, began: time.Now(), most: most, store: store, all: all, limits: limits, diskMost: 20 << 30}
	go func() {
		for ; ; time.Sleep(5 * time.Minute) {
			size, _ := sizeOf(data, 100000)
			a.disk.Store(size)
		}
	}()
	go func() {
		for range time.Tick(time.Second) {
			for _, r := range a.rooms() {
				r.mu.Lock()
				r.look(time.Now())
				r.mu.Unlock()
			}
		}
	}()
	return a
}

func (a *games) rooms() []*room {
	a.mu.Lock()
	defer a.mu.Unlock()
	all := []*room{}
	for _, g := range a.all {
		if r := g.playing(); r != nil {
			all = append(all, r)
		}
	}
	return all
}

func (g *game) playing() *room {
	g.mu.Lock()
	defer g.mu.Unlock()
	return g.room
}

// The room of a game, where there is room for one more: for its maker, and on the server.
func (a *games) open(g *game, edition int) (*room, error) {
	a.starting.Lock()
	defer a.starting.Unlock()
	if edition != a.edition(g) {
		return nil, errUpdated
	}
	if r := g.playing(); r != nil && r.count() > 0 {
		return r, nil
	}
	_, each := a.limits(g.Maker)
	count, theirs := 0, 0
	a.mu.Lock()
	here := slices.Contains(a.all, g)
	for _, o := range a.all {
		if r := o.playing(); r != nil && r.count() > 0 {
			count++
			if o.Maker == g.Maker {
				theirs++
			}
		}
	}
	a.mu.Unlock()
	switch {
	case !here:
		return nil, errors.New("This game is not here any more.")
	case each > 0 && theirs >= each:
		return nil, errors.New("Another game of the player who made this one is being played. Only so many of theirs may run at once.")
	case count >= a.most:
		return nil, fmt.Errorf("%d games are being played, the most this server can take. Try again later.", count)
	}
	g.mu.Lock()
	defer g.mu.Unlock()
	if g.room == nil {
		g.room = newRoom(g)
		g.room.stun = a.stun
		g.room.made = func() (string, []byte) { return a.beginning(g) }
		g.room.keep = func(turn int, save []byte) error { return a.keepSave(g, turn, save) }
		g.room.drop = func(turn int) { a.dropSave(g, turn) }
		g.room.subs = func() []substitute { return a.subsReady(g) }
		g.room.promote = func(account string) bool { return a.promote(g, account) }
		g.room.onWatch = func(account string) { a.watches(g, account) }
		if was, is := a.handed.take(g.ID); is { // (once: a room made later than this begins as any other)
			g.room.host, g.room.hosting, g.room.resumed = was.Host, was.Hosting, true
		}
	}
	return g.room, nil
}

// How the game stands, as its host says it.
func (g *game) said(text string) {
	var now status
	if len(text) < 16<<10 && json.Unmarshal([]byte(text), &now) == nil && len(now.Seats) <= 18 {
		for _, p := range now.Seats { // (everybody's list of games shows them: names, and no more)
			for _, word := range []string{p.Civ, p.Leader, p.State} {
				if len([]rune(word)) > 60 || strings.ContainsFunc(word, unicode.IsControl) {
					return
				}
			}
		}
		g.mu.Lock()
		g.status = &now
		g.mu.Unlock()
	}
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

func (a *games) create(in settings, from lists, maker *account) (*game, error) {
	in.Name = strings.TrimSpace(in.Name)
	switch {
	case in.Name == "" || len([]rune(in.Name)) > 60 || strings.ContainsFunc(in.Name, unicode.IsControl):
		return nil, errors.New("Give the game a name of up to 60 letters.")
	case len(in.Password) > 100:
		return nil, errors.New("A password has up to 100 letters.")
	case !in.modFits():
		return nil, errors.New("This mod cannot be used here.")
	case !modSum.MatchString(in.Rules) || !gameVersion.MatchString(in.Version):
		return nil, errors.New("This version of the game cannot be used here.")
	case in.Seats < 1 || in.Seats > 18:
		return nil, errors.New("A game has 1 to 18 players.")
	case in.Civs < max(2, in.Seats) || in.Civs > 18:
		return nil, errors.New("A game has at least 2 civilizations, one for each player, and at most 18.")
	case !from.fit():
		return nil, errors.New("This game's maps and leaders cannot be used here.")
	case !slices.Contains(from.Maps, in.Map) || !has(from.Sizes, in.Size) || !has(from.Speeds, in.Speed) || !has(from.Difficulties, in.Difficulty):
		return nil, errors.New("Choose the map and the rest from the lists.")
	case !in.restFits():
		return nil, errors.New("These options cannot be used here.")
	case in.Timer < -1 || in.Timer >= len(from.Timers) || in.Wait < 0 || in.Wait > 24*60:
		return nil, errors.New("Choose the times from the lists.")
	}
	in.Referee = in.Referee || in.Secret
	in.Watch = in.Watch && !in.Referee && !in.Through // (watchers of hidden games are to be substitute referees: not yet)
	var seed [4]byte
	rand.Read(seed[:])
	g := &game{ID: random()[:10], Maker: maker.ID, Seats: make([]seat, in.Seats), Seed: int(binary.LittleEndian.Uint32(seed[:])>>1) + 1, Made: time.Now(), Lists: from}
	password := in.Password
	in.Password = ""
	in.Edition, in.Before = 0, nil // (not for who makes it to say)
	g.Settings = in
	if in.Secret {
		g.Lock = make([]byte, 32)
		rand.Read(g.Lock)
	}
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

func (s *settings) modFits() bool {
	return (s.Mod == "" || mapWord.MatchString(s.Mod)) && modSum.MatchString(s.ModSum) && len(s.ModLabel) <= 80 && !strings.ContainsFunc(s.ModLabel, unicode.IsControl)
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
	if g.Judge != "" && same(g.Judge, player) {
		return errors.New("You are this game's referee. Leave that place first.")
	}
	if slices.Contains(g.Knew, player) {
		return errors.New("You have been this game's referee and seen all of it, so you cannot play in it.")
	}
	if g.Started && slices.ContainsFunc(g.watched, func(who string) bool { return same(who, player) }) {
		return errors.New("You have watched this game and seen all of it, so you cannot play in it.")
	}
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
	} else if (civ != "" || leader != "") && !g.Lists.leads(leader, civ, g.Settings.Options["GAMEOPTION_LEAD_ANY_CIV"]) {
		return errors.New("Choose a leader from the list.")
	}
	if mine >= 0 {
		g.Seats[mine] = seat{}
	}
	g.Seats[number] = seat{Owner: player, Name: name, Civ: civ, Leader: leader}
	g.Subs = slices.DeleteFunc(g.Subs, func(s substitute) bool { return same(s.Account, player) }) // (who plays stands by for nothing)
	g.plays(player)
	a.keep(g)
	return nil
}

// Of a hidden game that has begun, who has had a seat in it. (Before, there is no world yet that anybody could know.)
func (g *game) plays(player string) { // (games.mu held)
	if g.Started && player != "" && !slices.Contains(g.seated, player) { // (any game: watch.go)
		g.seated = append(g.seated, player)
	}
	if g.Settings.Secret && g.Started && player != "" && !slices.Contains(g.Played, player) {
		g.Played = append(g.Played, player)
	}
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
	if r := g.playing(); r != nil {
		r.vacant(number)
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
	for _, s := range g.Seats {
		g.plays(s.Owner)
	}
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
	at := map[*room]int{}
	judged := []*game{} // (theirs as the referee: the place and the key of their program go with them)
	rooms := []*room{}  // (where they may watch, or stand by)
	a.mu.Lock()
	for _, g := range a.all {
		if r := g.playing(); r != nil {
			rooms = append(rooms, r)
		}
		if n := len(g.Subs); n > 0 {
			if g.Subs = slices.DeleteFunc(g.Subs, func(s substitute) bool { return same(s.Account, player) }); len(g.Subs) != n {
				a.keep(g) // (a blocked account is not chosen as the referee)
			}
		}
		number := g.seatOf(player)
		if g.Judge != "" && same(g.Judge, player) {
			number = refereeSeat
			judged = append(judged, g)
		}
		if number >= 0 {
			if r := g.playing(); r != nil {
				at[r] = number
			}
		}
	}
	a.mu.Unlock()
	for r, number := range at {
		r.mu.Lock()
		if o := r.here[number]; o != nil && number == refereeSeat {
			r.refuse(o, "You are not this game's referee any more.")
		} else if o != nil {
			o.end()
		}
		r.mu.Unlock()
	}
	for _, r := range rooms {
		r.mu.Lock()
		for _, o := range r.watching {
			if same(o.account, player) {
				r.unwatch(o, "")
				o.end()
			}
		}
		for account, o := range r.standing {
			if same(account, player) {
				o.end()
			}
		}
		r.mu.Unlock()
	}
	for _, g := range judged {
		a.unjudged(g)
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
	g.stop(true)
	if err := os.RemoveAll(a.folder(g)); err != nil {
		log.Print(err)
	}
}

func (a *games) list(u *account, asked string) []map[string]any {
	a.mu.Lock()
	defer a.mu.Unlock()
	out := []map[string]any{}
	for _, g := range a.all {
		mine := g.seatOf(u.ID)
		in := mine >= 0 || g.runs(u) || slices.Contains(g.In, u.ID)
		if g.Settings.Hidden && !in && asked != g.ID {
			continue
		}
		seats := []map[string]any{}
		for i, s := range g.Seats {
			if g.Settings.Secret && i != mine { // (who plays what is for the game to show)
				s.Civ, s.Leader = "", ""
			}
			seats = append(seats, map[string]any{"name": s.Name, "civ": s.Civ, "leader": s.Leader, "taken": s.Owner != "", "mine": i == mine, "plays": g.Lists.called(s.Leader, s.Civ)})
		}
		var judge any // (none: anybody hosts this game)
		if g.Settings.Referee {
			judge = map[string]any{"name": g.JudgeName, "taken": g.Judge != "", "mine": g.Judge != "" && same(g.Judge, u.ID), "knew": slices.Contains(g.Knew, u.ID), "accepted": g.Judge != "" && g.accepted(g.Judge)}
		}
		g.mu.Lock()
		if about, is := judge.(map[string]any); is {
			about["here"] = g.room != nil && g.room.refereed()
			about["substitutes"], about["substitutesMost"] = subsShown(g, u), subsMost
		}
		out = append(out, map[string]any{"referee": judge, "id": g.ID, "settings": g.Settings, "started": g.Started, "seats": seats, "runs": g.runs(u),
			"made": u.ID == g.Maker, "locked": g.Hash != nil && !in, "size": called(g.Lists.Sizes, g.Settings.Size), "speed": called(g.Lists.Speeds, g.Settings.Speed), "difficulty": called(g.Lists.Difficulties, g.Settings.Difficulty), "running": g.room != nil && g.room.count() > 0, "watching": watchingOf(g.room), "watchHost": watchChanceOf(g.room), "status": g.status.to(g.Settings.Secret, mine), "updates": g.runs(u)})
		g.mu.Unlock()
	}
	return out
}

func called(all []named, what string) string {
	for _, n := range all {
		if n.Type == what {
			return n.Name
		}
	}
	return ""
}

func (l *lists) called(leader, of string) string {
	for _, c := range l.Civs {
		if c.Type == of {
			return called(c.Leaders, leader) + ", " + c.Name
		}
	}
	return ""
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

// Everybody leaves every game; none has a room until somebody comes again.
func (a *games) close() {
	a.mu.Lock()
	all := slices.Clone(a.all)
	a.mu.Unlock()
	for _, g := range all {
		g.stop(false)
	}
}

func (g *game) stop(forGood bool) {
	g.mu.Lock()
	r := g.room
	g.room = nil
	g.mu.Unlock()
	if r != nil {
		r.close(forGood)
	}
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

func watchingOf(r *room) int { // (g.mu held)
	if r == nil {
		return 0
	}
	return r.watchers()
}
