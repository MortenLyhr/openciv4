package main

import (
	"archive/zip"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strings"
	"time"
)

// The menu's "Report a Problem": one zip with what the game said, what differed between the players and the
// last save of a shared game, in a folder this program opens. Nothing is sent: the player sends it, or not.
//
// The log and the zip are in this program's own folder, where no game writes. What comes from the game's
// folder is opened through os.Root: a game could have put a link to another file of the player's there.

const (
	mostLogs   = 3         // of the last starts, in a report (kept: 5)
	mostLogged = 8 << 20   // of one log: its end
	mostSave   = 100 << 20 // a save larger than that is left out
)

func ownFolder(name string) string {
	notes := notesFile()
	if notes == "" {
		return ""
	}
	return filepath.Join(filepath.Dir(notes), name)
}

// Started by a click, this program and the game have nowhere to say anything: then it goes to a file.
// (OC4_START_LOG=1: always)
func keepLog() {
	if os.Getenv("OC4_START_LOG") != "1" {
		if info, err := os.Stdout.Stat(); err == nil && info.Mode()&os.ModeSocket == 0 {
			// (a device: on Windows a pipe would be taken for the null device too)
			if none, err := os.Stat(os.DevNull); err != nil || info.Mode()&os.ModeDevice == 0 || !os.SameFile(info, none) {
				return
			}
		}
	}
	folder := ownFolder("Logs")
	if folder == "" || os.MkdirAll(folder, 0o700) != nil {
		return
	}
	old := newest(os.DirFS(folder).(readDir), ".", ".txt")
	for i := 4; i < len(old); i++ {
		os.Remove(filepath.Join(folder, old[i]))
	}
	name := "openciv4 " + time.Now().Format("2006-01-02 15-04-05") + " " + nonce()[:4] + ".txt"
	f, err := os.OpenFile(filepath.Join(folder, name), os.O_CREATE|os.O_EXCL|os.O_WRONLY|os.O_APPEND, 0o600)
	if err != nil {
		return
	}
	os.Stdout, os.Stderr = f, f
}

type readDir interface {
	ReadDir(name string) ([]os.DirEntry, error)
}

// A folder's plain files with this ending, the newest first.
func newest(in readDir, folder, ending string) []string {
	list, _ := in.ReadDir(folder)
	when := map[string]time.Time{}
	var names []string
	for _, e := range list {
		if info, err := e.Info(); err == nil && info.Mode().IsRegular() && strings.EqualFold(filepath.Ext(e.Name()), ending) {
			names = append(names, e.Name())
			when[e.Name()] = info.ModTime()
		}
	}
	sort.SliceStable(names, func(i, j int) bool { return when[names[i]].After(when[names[j]]) })
	return names
}

var (
	ipv4    = regexp.MustCompile(`\b\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}\b`)
	ipv6    = regexp.MustCompile(`(?i)\[?\b[0-9a-f]{1,4}(:[0-9a-f]{0,4}){3,7}(\.\d{1,3}){0,3}\b\]?`)
	friends = regexp.MustCompile(`(?i)\b[a-z0-9-]+(\.[a-z0-9-]+)*\.ts\.net\b`)
)

// Without the player's folder (it has their name) and without the players' addresses.
func withoutNames(text string) string {
	if home, err := os.UserHomeDir(); err == nil && len(home) > 3 {
		for _, h := range []string{home, real(home)} {
			text = regexp.MustCompile("(?i)"+regexp.QuoteMeta(h)).ReplaceAllLiteralString(text, "~")
			text = regexp.MustCompile("(?i)"+regexp.QuoteMeta(filepath.ToSlash(h))).ReplaceAllLiteralString(text, "~")
		}
	}
	text = friends.ReplaceAllString(text, "<address>")
	text = ipv6.ReplaceAllString(text, "<address>")
	return ipv4.ReplaceAllStringFunc(text, func(a string) string {
		if a == "127.0.0.1" || a == "0.0.0.0" {
			return a
		}
		return "<address>"
	})
}

func (s *starter) report() string {
	path, err := s.writeReport()
	if err != nil {
		say("no report: %v", err)
		return "no"
	}
	say("a report is in %s", path)
	openFolder(filepath.Dir(path))
	return "yes"
}

func (s *starter) writeReport() (path string, err error) {
	folder := ownFolder("Reports")
	if folder == "" {
		return "", errors.New("no folder for it")
	}
	if err := os.MkdirAll(folder, 0o700); err != nil {
		return "", err
	}
	path = filepath.Join(folder, "OpenCiv4 report "+time.Now().Format("2006-01-02 15-04-05")+".zip")
	out, err := os.OpenFile(path, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600)
	if err != nil {
		return "", err
	}
	defer func() {
		out.Close()
		if err != nil {
			os.Remove(path)
		}
	}()
	z := zip.NewWriter(out)
	put := func(name string, from io.Reader) error {
		w, err := z.CreateHeader(&zip.FileHeader{Name: name, Method: zip.Deflate, Modified: time.Now()})
		if err == nil {
			_, err = io.Copy(w, from)
		}
		return err
	}
	if err := put("READ ME FIRST.txt", strings.NewReader(s.about())); err != nil {
		return "", err
	}
	// (text: the end of it, without names)
	text := func(name string, root *os.Root, file string) error {
		f, size := plainFile(root, file)
		if f == nil {
			return nil
		}
		defer f.Close()
		if size > mostLogged {
			f.Seek(size-mostLogged, io.SeekStart)
		}
		words, err := io.ReadAll(io.LimitReader(f, mostLogged))
		if err != nil {
			return nil
		}
		return put(name, strings.NewReader(withoutNames(strings.ToValidUTF8(string(words), "?"))))
	}
	if logs, err := os.OpenRoot(ownFolder("Logs")); err == nil {
		defer logs.Close()
		for i, name := range newest(logs.FS().(readDir), ".", ".txt") {
			if i == mostLogs {
				break
			}
			if err := text("logs/"+name, logs, name); err != nil {
				return "", err
			}
		}
	}
	// (what the game may write in: not through a link either)
	gameFolder := func(path string) *os.Root {
		if real(path) != path {
			return nil
		}
		root, err := os.OpenRoot(path)
		if err != nil {
			return nil
		}
		return root
	}
	if root := gameFolder(filepath.Join(s.own(), "Saves", "multi")); root != nil {
		defer root.Close()
		for i, name := range newest(root.FS().(readDir), ".", ".txt") {
			if i == 5 {
				break
			}
			if err := text("what differed/"+name, root, name); err != nil {
				return "", err
			}
		}
	}
	if root := gameFolder(filepath.Join(s.original(), "Saves", "multi", "auto")); root != nil {
		defer root.Close()
		for _, name := range newest(root.FS().(readDir), ".", ".CivBeyondSwordSave") {
			f, size := plainFile(root, name)
			if f == nil {
				continue
			}
			defer f.Close()
			if size <= mostSave {
				if err := put("last save/"+name, f); err != nil {
					return "", err
				}
			}
			break
		}
	}
	return path, z.Close()
}

func plainFile(root *os.Root, name string) (*os.File, int64) {
	if info, err := root.Lstat(name); err != nil || !info.Mode().IsRegular() {
		return nil, 0
	}
	f, err := root.Open(name)
	if err != nil {
		return nil, 0
	}
	info, err := f.Stat()
	if err != nil || !info.Mode().IsRegular() {
		f.Close()
		return nil, 0
	}
	return f, info.Size()
}

func (s *starter) about() string {
	release := s.release
	if release == "" {
		release = "built from source"
	}
	var mods []string
	for _, m := range s.modsThere() {
		mods = append(mods, "  "+clean(m.name))
	}
	if len(mods) == 0 {
		mods = []string{"  (none)"}
	}
	text := fmt.Sprintf(`OpenCiv4: a report you made with "Report a Problem".

Nothing has been sent. To help us find the problem, send this zip to us, together with:
  - what happened, and what you expected
  - about when it happened, and the turn
  - how many played, and who hosted
In a multiplayer game the other players' reports help too: ask each to make one.

What is in here:
  logs            what the game and its starter wrote down
  what differed   when the players' games were no longer the same: what was not
  last save       your last save of a multiplayer game, with the players' names in the game
Your own folder and the players' addresses are taken out of the texts. Look through them before you send
them, if you like: they are plain texts.

OpenCiv4  %s
System    %s %s, %s, %d processors
Made      %s
Mods there are:
%s
`, release, runtime.GOOS, runtime.GOARCH, systemVersion(), runtime.NumCPU(), time.Now().Format("2006-01-02 15:04 -0700"), strings.Join(mods, "\n"))
	if runtime.GOOS == "windows" {
		text = strings.ReplaceAll(text, "\n", "\r\n")
	}
	return text
}
