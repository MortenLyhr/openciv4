package main

import (
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strconv"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"
)

// The saved games of what somebody plays alone, kept for them: a second place beside their own browser. They are kept as the game wrote
// them and nobody else gets them. None is written over: another save with the same name is one more, until there are too many. A file is
// called <time>-<what is in it>-<its name in the player's Saves folder>, so there is no list beside them that could be wrong.
const (
	savesKept    = 100             // a player's
	savesSize    = 100 << 20       // all of a player's
	ownSaveMost  = 16 << 20        // one
	savePathMost = 160             // (a file's name has 255 letters at most, and these become 214 there)
	ownSaveWait  = 2 * time.Minute // one on its way here: each is held in memory until it is whole
	ownSavesOnce = 6               // on their way here at once, of all players
)

var saveID = regexp.MustCompile(`^[0-9]{13}-[0-9a-f]{16}$`)

type keptSave struct {
	ID   string `json:"id"`
	Path string `json:"path"` // in the Saves folder
	Time int64  `json:"time"` // when the game wrote it, in milliseconds
	Size int64  `json:"size"`
	file string
}

func (a *games) savesOf(player string) string { return filepath.Join(a.data, "saves", player) }

func (a *games) ownSaves(player string) []keptSave { // the newest first
	files, _ := os.ReadDir(a.savesOf(player))
	all := []keptSave{}
	for _, f := range files {
		if len(f.Name()) < 32 || !saveID.MatchString(f.Name()[:30]) {
			continue
		}
		path, err := base64.RawURLEncoding.DecodeString(f.Name()[31:])
		about, wrong := f.Info()
		if err != nil || wrong != nil || !about.Mode().IsRegular() {
			continue
		}
		at, _ := strconv.ParseInt(f.Name()[:13], 10, 64)
		all = append(all, keptSave{f.Name()[:30], string(path), at, about.Size(), filepath.Join(a.savesOf(player), f.Name())})
	}
	slices.SortFunc(all, func(x, y keptSave) int { return strings.Compare(y.ID, x.ID) })
	return all
}

func savePath(path string) bool {
	return len(path) <= savePathMost && utf8.ValidString(path) && strings.HasSuffix(path, ".CivBeyondSwordSave") && !strings.ContainsFunc(path, unicode.IsControl)
}

func automatic(path string) bool { return strings.Contains("/"+path, "/auto/") }

func (a *games) keepOwn(player, path string, at int64, save []byte) error {
	if !savePath(path) || at < 1e12 || at > time.Now().Add(24*time.Hour).UnixMilli() || len(save) == 0 {
		return errors.New("This is not a saved game.")
	}
	a.saving.Lock()
	defer a.saving.Unlock()
	if a.disk.Load() > a.diskMost/2 { // (the other half is the games' played here)
		return errors.New("The server has no room for more saved games.")
	}
	sum := sha256.Sum256(save)
	id := fmt.Sprintf("%013d-%s", at, hex.EncodeToString(sum[:8]))
	all := a.ownSaves(player)
	for _, s := range all {
		if s.Path == path && s.ID[14:] == id[14:] { // (it is here)
			return nil
		}
	}
	if err := os.MkdirAll(a.savesOf(player), 0o700); err != nil {
		return err
	}
	if err := written(filepath.Join(a.savesOf(player), id+"-"+base64.RawURLEncoding.EncodeToString([]byte(path))), save); err != nil {
		return err
	}
	a.disk.Add(int64(len(save)))
	all = a.ownSaves(player)
	size := int64(0)
	for _, s := range all {
		size += s.Size
	}
	for len(all) > 1 && (len(all) > savesKept || size > savesSize) { // the oldest goes, of those the game made by itself while there are more than a few
		last, autos := len(all)-1, 0
		for i, s := range all {
			if automatic(s.Path) {
				if autos++; autos > 5 {
					last = i
				}
			}
		}
		os.Remove(all[last].file)
		size -= all[last].Size
		all = slices.Delete(all, last, last+1)
	}
	return nil
}

func (s *server) saveWays(mux *http.ServeMux) {
	mux.HandleFunc("GET /api/v1/saves", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) { answer(w, s.games.ownSaves(u.ID)) }))
	one := func(do func(w http.ResponseWriter, r *http.Request, save keptSave)) http.HandlerFunc {
		return s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
			for _, save := range s.games.ownSaves(u.ID) {
				if save.ID == r.PathValue("id") {
					do(w, r, save)
					return
				}
			}
			fail(w, http.StatusNotFound, "This saved game is not here any more.")
		})
	}
	mux.HandleFunc("GET /api/v1/saves/{id}", one(func(w http.ResponseWriter, r *http.Request, save keptSave) {
		patient(w)
		f, err := os.Open(save.file)
		if err != nil {
			fail(w, http.StatusNotFound, "This saved game is not here any more.")
			return
		}
		defer f.Close()
		w.Header().Set("Content-Type", "application/octet-stream")
		http.ServeContent(w, r, "", time.Time{}, f)
	}))
	mux.HandleFunc("POST /api/v1/saves/{id}/delete", one(func(w http.ResponseWriter, r *http.Request, save keptSave) {
		if err := os.Remove(save.file); err != nil {
			fail(w, http.StatusInternalServerError, "It could not be deleted.")
			return
		}
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/saves", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		if !s.saves.take(u.ID) {
			fail(w, http.StatusTooManyRequests, "Too many saved games at once. Wait a minute.")
			return
		}
		// Each is held whole in memory: one of a player's at a time, a few of all, and none that takes long.
		if !s.saving.enter(u.ID, 1) {
			fail(w, http.StatusTooManyRequests, "One saved game at a time.")
			return
		}
		defer s.saving.leave(u.ID)
		if !s.saving.enter("", ownSavesOnce) {
			w.Header().Set("Retry-After", "5")
			fail(w, http.StatusServiceUnavailable, "The server is busy. Try again in a moment.")
			return
		}
		defer s.saving.leave("")
		http.NewResponseController(w).SetReadDeadline(time.Now().Add(ownSaveWait))
		save, err := io.ReadAll(http.MaxBytesReader(w, r.Body, ownSaveMost))
		if err != nil {
			fail(w, http.StatusBadRequest, "The saved game did not arrive.")
			return
		}
		at, _ := strconv.ParseInt(r.URL.Query().Get("time"), 10, 64)
		if err := s.games.keepOwn(u.ID, r.URL.Query().Get("path"), at, save); err != nil {
			fail(w, http.StatusBadRequest, err.Error())
			return
		}
		answer(w, true)
	}))
}
