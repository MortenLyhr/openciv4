package main

import (
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"log"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"sync"
	"time"
)

// A player, known by who Steam or Discord says they are. There is no password here to lose.
type account struct {
	ID             string
	Name           string // (what they were last called in a game, or at Discord)
	Steam, Discord string // their number there
	DiscordName    string
	Admin, Blocked bool
	Runs           bool   `json:"-"` // (an administrator, on a page that cannot do what one does)
	Creates        string // may make games: "" (nothing said), "asked", "yes", "no"
	MostMade       int    // games they may have, and may have running at once (0: as everybody)
	MostRunning    int
	Since, Seen    time.Time
	Sessions       map[string]time.Time // the browsers signed in (a hash of what each has), and until when
}

// Who may make games ("all" signed in, "approved" by an administrator, "admins" only), and how many each.
type options struct {
	Creates       string
	Made, Running int
}

var usual = options{Creates: "approved", Made: 3, Running: 1}

type accounts struct {
	cookies string // what their names begin with
	data    string
	store   *store

	mu      sync.Mutex
	discord string // this server's application at Discord (empty: no sign-in with Discord)
	options options
	all     []*account
}

const signedIn = 60 * 24 * time.Hour

var (
	errSetup   = errors.New("setup")   // no administrator yet
	errBlocked = errors.New("blocked") // by an administrator
	errTaken   = errors.New("taken")   // to be added to an account, but another's
)

func openAccounts(data string, store *store, all contents) (*accounts, error) {
	a := &accounts{data: data, store: store, discord: all.Discord, options: all.Options, all: all.Accounts}
	if a.ready() {
		return a, nil
	}
	_, err := a.setupKey()
	return a, err
}

func (a *accounts) keyFile() string { return filepath.Join(a.data, "setup-key") }

func (a *accounts) keep(u *account) error { // (a.mu held)
	err := a.store.account(u)
	if err != nil {
		log.Print(err)
	}
	return err
}

// The secret of the setup link: who signs in with it is an administrator, and it is gone.
func (a *accounts) setupKey() (string, error) {
	if key := a.currentKey(); key != "" {
		return key, nil
	}
	key := random()
	return key, os.WriteFile(a.keyFile(), []byte(key), 0o600)
}

func (a *accounts) currentKey() string {
	b, err := os.ReadFile(a.keyFile())
	if key := strings.TrimSpace(string(b)); err == nil && len(key) >= 20 {
		return key
	}
	return ""
}

func (a *accounts) isSetup(key string) bool {
	now := a.currentKey()
	return now != "" && same(key, now)
}

func (a *accounts) ready() bool { // somebody runs this server
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.hasAdmin()
}

func (a *accounts) hasAdmin() bool {
	return slices.ContainsFunc(a.all, func(u *account) bool { return u.Admin && !u.Blocked })
}

func hashOf(session string) string {
	sum := sha256.Sum256([]byte(session))
	return hex.EncodeToString(sum[:])
}

// Who is asking (a copy; nil: nobody signed in).
func (a *accounts) of(r *http.Request) *account {
	hash, page := a.sessionOf(r)
	if hash == "" {
		return nil
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.all {
		if until, is := u.Sessions[hash]; is && !u.Blocked && time.Now().Before(until) {
			if time.Since(u.Seen) > time.Hour {
				u.Seen = time.Now()
				a.keep(u)
			}
			copied := *u
			copied.Sessions = nil
			if page && u.Admin { // (makes games, but does not run the server from there)
				copied.Admin, copied.Runs, copied.Creates = false, true, "yes"
			}
			return &copied
		}
	}
	return nil
}

// Steam or Discord has said who this is: their account, a new one if need be, or one more way into the account they have.
// The answer is what their browser is to have from now on.
func (a *accounts) signIn(service, number, name, into string, setup, page bool) (string, error) {
	a.mu.Lock()
	defer a.mu.Unlock()
	if !setup && !a.hasAdmin() {
		return "", errSetup
	}
	at := func(u *account) *string {
		if service == "steam" {
			return &u.Steam
		}
		return &u.Discord
	}
	var u *account
	for _, o := range a.all {
		if *at(o) == number {
			u = o
		}
	}
	if into != "" {
		if u != nil && u.ID != into {
			return "", errTaken
		}
		for _, o := range a.all {
			if o.ID == into {
				u = o
			}
		}
	}
	if u == nil {
		u = &account{ID: random(), Since: time.Now()}
		a.all = append(a.all, u)
	}
	if u.Blocked {
		return "", errBlocked
	}
	*at(u) = number
	if service == "discord" {
		u.DiscordName = string([]rune(name)[:min(64, len([]rune(name)))])
	}
	if u.Name == "" {
		u.Name = fitName(name)
	}
	if setup {
		if err := os.Remove(a.keyFile()); err != nil { // (one use: no second administrator from the same link)
			return "", err
		}
		u.Admin = true
	}
	u.Seen = time.Now()
	for hash, until := range u.Sessions {
		if time.Now().After(until) {
			delete(u.Sessions, hash)
		}
	}
	if u.Sessions == nil {
		u.Sessions = map[string]time.Time{}
	}
	for len(u.Sessions) >= 20 { // (the oldest goes)
		oldest := ""
		for hash, until := range u.Sessions {
			if oldest == "" || until.Before(u.Sessions[oldest]) {
				oldest = hash
			}
		}
		delete(u.Sessions, oldest)
	}
	session := random()
	hash := hashOf(session)
	if page {
		hash = "page:" + hash
	}
	u.Sessions[hash] = time.Now().Add(signedIn)
	return session, a.keep(u)
}

func (a *accounts) signOut(r *http.Request) {
	if hash, _ := a.sessionOf(r); hash != "" {
		a.mu.Lock()
		defer a.mu.Unlock()
		for _, u := range a.all {
			if _, is := u.Sessions[hash]; is {
				delete(u.Sessions, hash)
				a.keep(u)
			}
		}
	}
}

func (a *accounts) forget(id string) error {
	a.mu.Lock()
	defer a.mu.Unlock()
	if a.isAdmin(id) {
		return errors.New("You run this server. Another administrator has to take that from you first.")
	}
	if err := a.store.forget(id); err != nil {
		return err
	}
	a.all = slices.DeleteFunc(a.all, func(u *account) bool { return u.ID == id })
	return nil
}

func (a *accounts) called(id, name string) {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.all {
		if u.ID == id && u.Name != name {
			u.Name = name
			a.keep(u)
		}
	}
}

// What an administrator says about somebody.
type standing struct {
	Blocked, Admin        bool
	Creates               string
	MostMade, MostRunning int
}

func (a *accounts) set(id string, now standing) error {
	if !slices.Contains([]string{"", "asked", "yes", "no"}, now.Creates) || now.MostMade < 0 || now.MostMade > 100 || now.MostRunning < 0 || now.MostRunning > 100 {
		return errors.New("Choose from what is there.")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.all {
		if u.ID == id {
			u.Blocked, u.Admin, u.Creates, u.MostMade, u.MostRunning = now.Blocked, now.Admin && !now.Blocked, now.Creates, now.MostMade, now.MostRunning
			if u.Blocked {
				u.Sessions = nil
			}
			return a.keep(u)
		}
	}
	return errors.New("This account is not here any more.")
}

func (a *accounts) setOptions(o options) error {
	if !slices.Contains([]string{"all", "approved", "admins"}, o.Creates) || o.Made < 1 || o.Made > 100 || o.Running < 1 || o.Running > 100 {
		return errors.New("Choose from what is there: 1 to 100 games.")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	a.options = o
	return a.store.settings(a.discord, a.options)
}

// Whether they may make games: "yes", "ask" (they can ask for it), "asked", "no".
func (a *accounts) isAdmin(id string) bool { // (a.mu held)
	return slices.ContainsFunc(a.all, func(u *account) bool { return u.ID == id && u.Admin })
}

func (a *accounts) creates(u *account) string {
	a.mu.Lock()
	defer a.mu.Unlock()
	switch {
	case u.Admin:
		return "yes"
	case u.Creates == "no" || a.options.Creates == "admins" && !a.isAdmin(u.ID):
		return "no"
	case u.Creates == "yes" || a.options.Creates == "all":
		return "yes"
	case u.Creates == "asked":
		return "asked"
	}
	return "ask"
}

func (a *accounts) ask(id string) error {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.all {
		if u.ID == id && u.Creates == "" && a.options.Creates == "approved" {
			u.Creates = "asked"
			return a.keep(u)
		}
	}
	return errors.New("There is nothing to ask for.")
}

func (a *accounts) blocked(id string) bool {
	a.mu.Lock()
	defer a.mu.Unlock()
	return !slices.ContainsFunc(a.all, func(u *account) bool { return u.ID == id && !u.Blocked })
}

func (a *accounts) asking() int {
	a.mu.Lock()
	defer a.mu.Unlock()
	n := 0
	for _, u := range a.all {
		if u.Creates == "asked" && !u.Blocked {
			n++
		}
	}
	return n
}

// How many games somebody may have, and may have running (0: any number).
func (a *accounts) limits(id string) (made, running int) {
	a.mu.Lock()
	defer a.mu.Unlock()
	made, running = a.options.Made, a.options.Running
	for _, u := range a.all {
		if u.ID == id {
			if u.Admin {
				return 0, 0
			}
			if u.MostMade > 0 {
				made = u.MostMade
			}
			if u.MostRunning > 0 {
				running = u.MostRunning
			}
		}
	}
	return made, running
}

func (a *accounts) discordID() string {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.discord
}

var clientID = regexp.MustCompile(`^[0-9]{16,22}$`)

func (a *accounts) setDiscord(id string) error {
	id = strings.TrimSpace(id)
	if id != "" && !clientID.MatchString(id) {
		return errors.New("The Client ID is a number of about 19 digits.")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	a.discord = id
	return a.store.settings(a.discord, a.options)
}
