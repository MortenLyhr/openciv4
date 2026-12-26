package main

import (
	"bufio"
	"compress/gzip"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"regexp"
	"sync"
)

// The game's rules (XML, Python, map scripts: about 40 MB of the game's 3.5 GB), which the server plays by. Who sets the server
// up sends them from their own copy of the game with their browser; they stay in the data folder and are never handed out.

const (
	rulesPacked = 40 << 20
	rulesOpen   = 200 << 20
	rulesFiles  = 5000
)

var ruleFile = regexp.MustCompile(`(?i)^((Warlords|Beyond the Sword)/)?(Assets|PublicMaps|Resource)/[^\\:*?"<>|\x00-\x1f]+\.(xml|py)$`)

type rules struct {
	folder string // the folder of the game, or of its rules
	load   func() ([]*mod, error)

	mu  sync.Mutex // (one at a time)
	has bool
}

func hasRules(folder string) bool {
	_, err := os.Stat(filepath.Join(folder, "Beyond the Sword", "Assets", "XML"))
	return err == nil
}

// The body: gzip over file after file, each the length of its path, the path, its size, its bytes (little endian, 4 bytes a number).
func unpackRules(body io.Reader, into string) error {
	open, err := gzip.NewReader(bufio.NewReader(body))
	if err != nil {
		return err
	}
	left := int64(rulesOpen)
	for count := 0; ; count++ {
		var length, size uint32
		if err := binary.Read(open, binary.LittleEndian, &length); err == io.EOF {
			break
		} else if err != nil {
			return err
		}
		if length > 300 || count >= rulesFiles {
			return errors.New("too much")
		}
		path := make([]byte, length)
		if _, err := io.ReadFull(open, path); err != nil {
			return err
		}
		if err := binary.Read(open, binary.LittleEndian, &size); err != nil {
			return err
		}
		if left -= int64(size); left < 0 {
			return errors.New("too much")
		}
		name := filepath.FromSlash(string(path))
		if !ruleFile.Match(path) || !filepath.IsLocal(name) || filepath.Clean(name) != name {
			return fmt.Errorf("%q is no file of the rules", path)
		}
		at := filepath.Join(into, name)
		if err := os.MkdirAll(filepath.Dir(at), 0o700); err != nil {
			return err
		}
		f, err := os.OpenFile(at, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600)
		if err != nil {
			return err
		}
		_, err = io.CopyN(f, open, int64(size))
		if err = errors.Join(err, f.Close()); err != nil {
			return err
		}
	}
	if !hasRules(into) {
		return errors.New("the rules of Beyond the Sword are not in it")
	}
	return nil
}

func (s *server) takeRules(w http.ResponseWriter, r *http.Request) {
	if !s.mayset(r) {
		fail(w, http.StatusForbidden, "Only an administrator can do this.")
		return
	}
	s.rules.mu.Lock()
	defer s.rules.mu.Unlock()
	if s.rules.has {
		fail(w, http.StatusConflict, "The server has the game's rules already.")
		return
	}
	patient(w)
	part := s.rules.folder + ".part"
	os.RemoveAll(part)
	defer os.RemoveAll(part)
	if err := unpackRules(http.MaxBytesReader(w, r.Body, rulesPacked), part); err != nil {
		fail(w, http.StatusBadRequest, "These files could not be taken: "+err.Error())
		return
	}
	if err := os.Rename(part, s.rules.folder); err != nil {
		fail(w, http.StatusInternalServerError, "The files could not be kept: "+err.Error())
		return
	}
	mods, err := s.rules.load()
	if err != nil {
		os.RemoveAll(s.rules.folder)
		fail(w, http.StatusBadRequest, "The game does not start with these files. "+err.Error())
		return
	}
	s.games.setMods(mods)
	s.rules.has = true
	answer(w, true)
}

func (r *rules) there() bool {
	r.mu.Lock()
	defer r.mu.Unlock()
	return r.has
}
