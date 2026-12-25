package main

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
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
	Since, Seen    time.Time
	Sessions       map[string]time.Time // the browsers signed in (a hash of what each has), and until when
}

type accounts struct {
	data string

	mu   sync.Mutex
	kept struct {
		DiscordID string // this server's application at Discord (empty: no sign-in with Discord)
		All       []*account
	}
}

const signedIn = 60 * 24 * time.Hour

var (
	errSetup   = errors.New("setup")   // no administrator yet
	errBlocked = errors.New("blocked") // by an administrator
	errTaken   = errors.New("taken")   // to be added to an account, but another's
)

func openAccounts(data string) (*accounts, error) {
	a := &accounts{data: data}
	b, err := os.ReadFile(a.file())
	if err == nil {
		err = json.Unmarshal(b, &a.kept)
	} else if errors.Is(err, os.ErrNotExist) {
		err = nil
	}
	if err == nil && !a.ready() {
		_, err = a.setupKey()
	}
	return a, err
}

func (a *accounts) file() string    { return filepath.Join(a.data, "accounts.json") }
func (a *accounts) keyFile() string { return filepath.Join(a.data, "setup-key") }

func (a *accounts) keep() error { // (a.mu held)
	b, _ := json.MarshalIndent(a.kept, "", "\t")
	err := os.WriteFile(a.file()+".part", b, 0o600)
	if err == nil {
		err = os.Rename(a.file()+".part", a.file())
	}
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
	return slices.ContainsFunc(a.kept.All, func(u *account) bool { return u.Admin && !u.Blocked })
}

func hashOf(session string) string {
	sum := sha256.Sum256([]byte(session))
	return hex.EncodeToString(sum[:])
}

// Who is asking (a copy; nil: nobody signed in).
func (a *accounts) of(r *http.Request) *account {
	c, err := r.Cookie("oc4-session")
	if err != nil || c.Value == "" {
		return nil
	}
	hash := hashOf(c.Value)
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.kept.All {
		if until, is := u.Sessions[hash]; is && !u.Blocked && time.Now().Before(until) {
			if time.Since(u.Seen) > time.Hour {
				u.Seen = time.Now()
				a.keep()
			}
			copied := *u
			copied.Sessions = nil
			return &copied
		}
	}
	return nil
}

// Steam or Discord has said who this is: their account, a new one if need be, or one more way into the account they have.
// The answer is what their browser is to have from now on.
func (a *accounts) signIn(service, number, name, into string, setup bool) (string, error) {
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
	for _, o := range a.kept.All {
		if *at(o) == number {
			u = o
		}
	}
	if into != "" {
		if u != nil && u.ID != into {
			return "", errTaken
		}
		for _, o := range a.kept.All {
			if o.ID == into {
				u = o
			}
		}
	}
	if u == nil {
		u = &account{ID: random(), Since: time.Now()}
		a.kept.All = append(a.kept.All, u)
	}
	if u.Blocked {
		return "", errBlocked
	}
	*at(u) = number
	if service == "discord" {
		u.DiscordName = name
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
	session := random()
	u.Sessions[hashOf(session)] = time.Now().Add(signedIn)
	return session, a.keep()
}

func (a *accounts) signOut(r *http.Request) {
	if c, err := r.Cookie("oc4-session"); err == nil {
		a.mu.Lock()
		defer a.mu.Unlock()
		for _, u := range a.kept.All {
			if _, is := u.Sessions[hashOf(c.Value)]; is {
				delete(u.Sessions, hashOf(c.Value))
				a.keep()
			}
		}
	}
}

func (a *accounts) called(id, name string) {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.kept.All {
		if u.ID == id && u.Name != name {
			u.Name = name
			a.keep()
		}
	}
}

// An administrator blocks somebody, or makes them one of their own.
func (a *accounts) set(id string, blocked, admin bool) error {
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, u := range a.kept.All {
		if u.ID == id {
			u.Blocked, u.Admin = blocked, admin && !blocked
			if blocked {
				u.Sessions = nil
			}
			return a.keep()
		}
	}
	return errors.New("This account is not here any more.")
}

func (a *accounts) discordID() string {
	a.mu.Lock()
	defer a.mu.Unlock()
	return a.kept.DiscordID
}

var clientID = regexp.MustCompile(`^[0-9]{16,22}$`)

func (a *accounts) setDiscord(id string) error {
	id = strings.TrimSpace(id)
	if id != "" && !clientID.MatchString(id) {
		return errors.New("The Client ID is a number of about 19 digits.")
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	a.kept.DiscordID = id
	return a.keep()
}
