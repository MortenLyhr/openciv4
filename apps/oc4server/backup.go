package main

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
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

// A copy of the server in one file: a zip with server.db (players, games, settings; nobody's sign-in) and each game's save. The
// game's rules are not in it: they are sent at the setup, as the first time. One is made every day, and the last seven are kept.
// (What players keep here of games they play alone is not in it: each has those in their own browser, too.)
type backups struct {
	data     string
	accounts *accounts
	games    *games
	mu       sync.Mutex // (one at a time)
}

const (
	backupsKept = 7
	backupMost  = 1 << 30 // of one that is sent here
	saveMost    = 64 << 20
)

var (
	backupName = regexp.MustCompile(`^openciv4-server-[0-9]{4}-[0-9]{2}-[0-9]{2}-[0-9]{6}\.zip$`)
	backupSave = regexp.MustCompile(`^games/([A-Z0-9]{10})/(game\.CivBeyondSwordSave(\.players)?|before-[0-9]{1,6}\.CivBeyondSwordSave)$`)
	accountID  = regexp.MustCompile(`^[A-Z0-9]{20,40}$`)
)

func (b *backups) folder() string { return filepath.Join(b.data, "backups") }

func (b *backups) list() []string { // the newest first
	all := []string{}
	files, _ := os.ReadDir(b.folder())
	for _, f := range files {
		if backupName.MatchString(f.Name()) {
			all = append(all, f.Name())
		}
	}
	slices.Sort(all)
	slices.Reverse(all)
	return all
}

func (b *backups) daily() {
	for ; ; time.Sleep(10 * time.Minute) {
		if all := b.list(); len(all) > 0 {
			if about, err := os.Stat(filepath.Join(b.folder(), all[0])); err == nil && time.Since(about.ModTime()) < 24*time.Hour {
				continue
			}
		}
		if _, err := b.make(); err != nil {
			log.Printf("no copy of the server today: %v", err)
		}
	}
}

func (b *backups) make() (string, error) {
	b.mu.Lock()
	defer b.mu.Unlock()
	return b.makeOne()
}

func (b *backups) makeOne() (string, error) { // (b.mu held)
	if err := os.MkdirAll(b.folder(), 0o700); err != nil {
		return "", err
	}
	work, err := os.MkdirTemp(b.folder(), "part-")
	if err != nil {
		return "", err
	}
	defer os.RemoveAll(work)
	db := filepath.Join(work, "server.db")
	ids, err := b.writeTo(db)
	if err != nil {
		return "", err
	}
	part := filepath.Join(work, "backup.zip")
	out, err := os.OpenFile(part, os.O_CREATE|os.O_WRONLY, 0o600)
	if err != nil {
		return "", err
	}
	z := zip.NewWriter(out)
	add := func(name, file string) error {
		in, err := os.Open(file)
		if err != nil {
			return err
		}
		defer in.Close()
		w, err := z.CreateHeader(&zip.FileHeader{Name: name, Method: zip.Deflate, Modified: time.Now()})
		if err == nil {
			_, err = io.Copy(w, io.LimitReader(in, saveMost))
		}
		return err
	}
	err = add("server.db", db)
	for _, id := range ids {
		for _, name := range slices.Concat(saveFiles, beforeFiles(filepath.Join(b.data, "games", id))) {
			file := filepath.Join(b.data, "games", id, name)
			if isSave(file) {
				if e := add("games/"+id+"/"+name, file); e != nil { // (one game spoils no copy of the others)
					log.Printf("not in the copy: %s: %v", file, e)
				}
			} else if _, e := os.Lstat(file); e == nil {
				log.Printf("not in the copy, for it is no save: %s", file)
			}
		}
	}
	if err = errors.Join(err, z.Close(), out.Sync(), out.Close()); err != nil {
		return "", err
	}
	name := "openciv4-server-" + time.Now().Format("2006-01-02-150405") + ".zip"
	if err := os.Rename(part, filepath.Join(b.folder(), name)); err != nil {
		return "", err
	}
	if all := b.list(); len(all) > backupsKept {
		for _, old := range all[backupsKept:] {
			os.Remove(filepath.Join(b.folder(), old))
		}
	}
	return name, nil
}

func (b *backups) writeTo(file string) ([]string, error) {
	s, err := openStore(file)
	if err != nil {
		return nil, err
	}
	defer s.close()
	b.accounts.mu.Lock()
	defer b.accounts.mu.Unlock()
	b.games.mu.Lock()
	defer b.games.mu.Unlock()
	all := contents{Discord: b.accounts.discord, Options: b.accounts.options, Games: b.games.all}
	for _, u := range b.accounts.all {
		copied := *u
		copied.Sessions = nil
		all.Accounts = append(all.Accounts, &copied)
	}
	ids := []string{}
	for _, g := range all.Games {
		ids = append(ids, g.ID)
	}
	return ids, s.write(all)
}

// The server becomes what the copy says. What it was before is kept as a copy of its own. Who does it stays an administrator, and
// signed in; all others sign in again.
func (b *backups) restore(file string, me string) error {
	b.mu.Lock()
	defer b.mu.Unlock()
	z, err := zip.OpenReader(file)
	if err != nil {
		return errors.New("This is not a copy of a server.")
	}
	defer z.Close()
	if err := os.MkdirAll(b.folder(), 0o700); err != nil {
		return err
	}
	work, err := os.MkdirTemp(b.folder(), "part-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(work)
	seen, total := map[string]bool{}, int64(0)
	for _, f := range z.File {
		if f.Name != "server.db" && !backupSave.MatchString(f.Name) || seen[f.Name] || len(seen) > 2000 {
			return fmt.Errorf("This is not a copy of a server: %.80q is in it.", f.Name)
		}
		seen[f.Name] = true
		n, err := unzip(f, filepath.Join(work, filepath.FromSlash(f.Name)))
		if err != nil {
			return fmt.Errorf("The copy cannot be read: %w", err)
		}
		if total += n; total > 4*backupMost {
			return errors.New("The copy is too big.")
		}
	}
	if !seen["server.db"] {
		return errors.New("This is not a copy of a server.")
	}
	s, err := openStore(filepath.Join(work, "server.db"))
	if err != nil {
		return fmt.Errorf("The copy cannot be read: %w", err)
	}
	all, err := s.read()
	s.close()
	if err == nil {
		err = fits(all)
	}
	if err != nil {
		return fmt.Errorf("The copy cannot be read: %w", err)
	}
	if _, err := b.makeOne(); err != nil {
		return fmt.Errorf("The server as it is could not be copied first: %w", err)
	}

	b.games.starting.Lock() // (none is started until it is done)
	defer b.games.starting.Unlock()
	b.games.close()
	b.accounts.mu.Lock()
	defer b.accounts.mu.Unlock()
	b.games.mu.Lock()
	defer b.games.mu.Unlock()
	for _, u := range b.accounts.all {
		if u.ID != me {
			continue
		}
		at := slices.IndexFunc(all.Accounts, func(o *account) bool {
			return o.Steam != "" && o.Steam == u.Steam || o.Discord != "" && o.Discord == u.Discord
		})
		if at < 0 {
			at = len(all.Accounts)
			all.Accounts = append(all.Accounts, u)
		}
		mine := all.Accounts[at]
		mine.Admin, mine.Blocked, mine.Sessions = true, false, u.Sessions
	}
	saves, before := filepath.Join(b.data, "games"), filepath.Join(work, "before")
	if err := os.MkdirAll(filepath.Join(work, "games"), 0o700); err != nil {
		return err
	}
	if err := os.Rename(saves, before); err != nil && !errors.Is(err, os.ErrNotExist) {
		return err
	}
	err = os.Rename(filepath.Join(work, "games"), saves)
	if err == nil {
		err = b.accounts.store.write(all)
	}
	if err != nil { // (as it was)
		os.RemoveAll(saves)
		return errors.Join(err, os.Rename(before, saves))
	}
	b.accounts.discord, b.accounts.options, b.accounts.all = all.Discord, all.Options, all.Accounts
	b.games.all = all.Games
	return nil
}

func unzip(f *zip.File, to string) (int64, error) {
	if err := os.MkdirAll(filepath.Dir(to), 0o700); err != nil {
		return 0, err
	}
	in, err := f.Open()
	if err != nil {
		return 0, err
	}
	defer in.Close()
	out, err := os.OpenFile(to, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600)
	if err != nil {
		return 0, err
	}
	n, err := io.Copy(out, io.LimitReader(in, saveMost+1))
	if n > saveMost {
		err = errors.New("too big")
	}
	return n, errors.Join(err, out.Close())
}

// (a copy may be anybody's work: names that become paths, numbers that become arguments)
func fits(all contents) error {
	bad := errors.New("something in it does not fit")
	if all.Discord != "" && !clientID.MatchString(all.Discord) || !slices.Contains([]string{"all", "approved", "admins"}, all.Options.Creates) || len(all.Games) > 200 {
		return bad
	}
	plain := regexp.MustCompile(`^[A-Z0-9_]{0,60}$`)
	for _, u := range all.Accounts {
		if !accountID.MatchString(u.ID) || u.Name != fitName(u.Name) || u.Steam != "" && !steamNumber.MatchString(u.Steam) || u.Discord != "" && !discordID.MatchString(u.Discord) {
			return bad
		}
		u.Sessions = nil
	}
	for _, g := range all.Games {
		s := g.Settings
		if !gameID.MatchString(g.ID) || len(g.Seats) < 1 || len(g.Seats) > 18 || s.Civs < 2 || s.Civs > 18 || len([]rune(s.Name)) > 60 ||
			!s.modFits() || s.Edition < 0 || s.Edition > 999999 || s.Before != nil && !s.Before.asKept() || strings.ContainsAny(s.Map, `/\`) || strings.HasPrefix(s.Map, "-") || !plain.MatchString(s.Size) || !plain.MatchString(s.Speed) || !plain.MatchString(s.Difficulty) {
			return bad
		}
		if g.JudgeName != fitName(g.JudgeName) || s.Secret != (len(g.Lock) == 32) || s.Secret && !s.Referee {
			return bad
		}
		for _, p := range g.Seats {
			if p.Name != fitName(p.Name) || !plain.MatchString(p.Civ) || !plain.MatchString(p.Leader) {
				return bad
			}
		}
	}
	return nil
}

func (s *server) backupWays(mux *http.ServeMux, admin func(handler) http.HandlerFunc) {
	give := func(w http.ResponseWriter, r *http.Request, name string) {
		f, err := os.Open(filepath.Join(s.backups.folder(), name))
		if err != nil {
			fail(w, http.StatusNotFound, "This copy is not here any more.")
			return
		}
		defer f.Close()
		w.Header().Set("Content-Type", "application/zip")
		w.Header().Set("Content-Disposition", `attachment; filename="`+name+`"`)
		http.ServeContent(w, r, "", time.Time{}, f)
	}
	mux.HandleFunc("GET /api/v1/admin/backups/{name}", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
		if name := r.PathValue("name"); backupName.MatchString(name) {
			give(w, r, name)
		} else {
			fail(w, http.StatusNotFound, "This copy is not here any more.")
		}
	}))
	mux.HandleFunc("POST /api/v1/admin/backups", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
		if name, err := s.backups.make(); err != nil {
			fail(w, http.StatusInternalServerError, "The copy could not be made: "+err.Error())
		} else {
			answer(w, name)
		}
	}))
	restored := func(w http.ResponseWriter, err error) {
		if err != nil {
			fail(w, http.StatusBadRequest, err.Error())
		} else {
			answer(w, true)
		}
	}
	mux.HandleFunc("POST /api/v1/admin/backups/{name}/restore", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
		if name := r.PathValue("name"); backupName.MatchString(name) {
			restored(w, s.backups.restore(filepath.Join(s.backups.folder(), name), u.ID))
		} else {
			fail(w, http.StatusNotFound, "This copy is not here any more.")
		}
	}))
	mux.HandleFunc("POST /api/v1/admin/restore", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
		patient(w)
		f, err := os.CreateTemp(s.backups.data, "sent-*.zip")
		if err != nil {
			fail(w, http.StatusInternalServerError, "The file could not be kept: "+err.Error())
			return
		}
		defer os.Remove(f.Name())
		_, err = io.Copy(f, http.MaxBytesReader(w, r.Body, backupMost))
		if err = errors.Join(err, f.Close()); err != nil {
			fail(w, http.StatusBadRequest, "The file did not arrive: "+err.Error())
			return
		}
		restored(w, s.backups.restore(f.Name(), u.ID))
	}))
}
