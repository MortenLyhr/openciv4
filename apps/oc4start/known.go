package main

import (
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strings"
	"time"
)

// The mods the player has said yes to, by folder: the fingerprint of the files each had then, and what it
// may do. While the files are the same nothing is asked again; when they are not, the player is. The file
// is where no game can write. (OC4_START_NOTES: another file, for tests)

type record struct {
	Files   string          `json:"files"`             // the fingerprint
	Name    string          `json:"name"`              // as shown
	Version string          `json:"version,omitempty"` // (a listed mod's)
	Zips    string          `json:"zips,omitempty"`    // ... and the checksums of its downloads
	From    string          `json:"from,omitempty"`    // where it was installed from
	Listed  bool            `json:"listed,omitempty"`  // installed by this program from OpenCiv4's list
	Since   string          `json:"since"`             // the day of the yes
	Art     bool            `json:"art,omitempty"`     // pictures over any game, not a mod to be loaded
	May     map[string]bool `json:"may,omitempty"`     // folders of its own it asked to write in, and the answer
	Changes bool            `json:"changes,omitempty"` // the one before had changes of the player's: ask (changes.go)
	Notes   []string        `json:"notes,omitempty"`   // ... and what to tell them then
}

const (
	modNew       = "new"
	modUnchanged = "unchanged"
	modChanged   = "changed"
)

const mostFolders = 3 // a mod may ask for

// Where BUG, and the mods made with it, keep the player's settings (its BugPath.py, SETTINGS_FOLDER).
const settingsFolder = "UserSettings"

func notesFile() string {
	if p := os.Getenv("OC4_START_NOTES"); p != "" {
		return p
	}
	folder, err := os.UserConfigDir()
	if err != nil {
		return ""
	}
	return filepath.Join(folder, "OpenCiv4", "mods-known.json")
}

func records() map[string]record {
	out := map[string]record{}
	if text, err := os.ReadFile(notesFile()); err == nil && json.Unmarshal(text, &out) != nil {
		say("%s cannot be read: the mods are asked about again", notesFile())
		return map[string]record{}
	}
	return out
}

// (read again first: another OpenCiv4 may be open)
func keepRecord(mod string, r record) error {
	path := notesFile()
	if path == "" {
		return errors.New("no folder for settings")
	}
	all := records()
	all[mod] = r
	text, err := json.MarshalIndent(all, "", "\t")
	if err != nil {
		return err
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o700); err != nil {
		return err
	}
	next := path + "." + nonce()
	if err := os.WriteFile(next, text, 0o600); err != nil {
		return err
	}
	if err := os.Rename(next, path); err != nil {
		os.Remove(next)
		return err
	}
	return nil
}

func today() string { return time.Now().Format("2006-01-02") }

// What the system's file windows leave in folders, and the old installer's receipt.
func beside(rel string) bool {
	switch strings.ToLower(filepath.Base(rel)) {
	case ".ds_store", "thumbs.db", "desktop.ini":
		return true
	}
	return rel == "openciv4-installed.txt"
}

// A checksum over a mod's files: every name, size and content, but for the folders it saves settings in
// (which hold nothing that runs: grantable). strict: an unpacked zip, with nothing but files and folders.
func fingerprint(mod string, without map[string]bool, strict bool) (string, error) {
	var lines []string
	err := filepath.WalkDir(mod, func(p string, e os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		rel, err := filepath.Rel(mod, p)
		if err != nil {
			return err
		}
		rel = filepath.ToSlash(rel)
		if _, out := without[rel]; out {
			if !e.IsDir() {
				return fmt.Errorf("%s is no folder any more", rel)
			}
			return filepath.SkipDir
		}
		if e.IsDir() || beside(rel) && e.Type().IsRegular() {
			return nil
		}
		if e.Type()&os.ModeSymlink != 0 && !strict {
			to, err := os.Readlink(p)
			if err != nil {
				return err
			}
			lines = append(lines, fmt.Sprintf("%q -> %q", rel, to))
			return nil
		}
		if !e.Type().IsRegular() {
			return fmt.Errorf("%s is not an ordinary file", rel)
		}
		sum, err := fileSum(p)
		if err != nil {
			return err
		}
		lines = append(lines, fmt.Sprintf("%q %s", rel, sum))
		return nil
	})
	if err != nil {
		return "", err
	}
	sort.Strings(lines)
	all := sha256.Sum256([]byte(strings.Join(lines, "\n")))
	return hex.EncodeToString(all[:]), nil
}

func fileSum(path string) (string, error) {
	f, err := os.Open(path)
	if err != nil {
		return "", err
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// Whether a mod is one the player said yes to, with the same files.
func look(mod string) (string, record) {
	r, ok := records()[mod]
	if !ok {
		return modNew, record{}
	}
	for folder := range r.May {
		// (a settings folder that now holds something that runs, or is a link elsewhere)
		path := filepath.Join(mod, filepath.FromSlash(folder))
		if _, err := os.Lstat(path); err == nil {
			if f, ok := grantableIn(mod, path); !ok || f != path {
				return modChanged, r
			}
		}
	}
	files, err := fingerprint(mod, r.May, false)
	if err != nil || files != r.Files {
		return modChanged, r
	}
	return modUnchanged, r
}

func modName(mod string) string { return clean(filepath.Base(mod)) }

// A name from elsewhere, fit for a question or a line.
func clean(s string) string {
	s = strings.Map(func(r rune) rune {
		if r < 32 || r == 127 || r >= 0x80 && r < 0xa0 || r >= 0x2028 && r <= 0x202e || r >= 0x2066 && r <= 0x2069 {
			return -1
		}
		return r
	}, strings.ToValidUTF8(s, "?"))
	if r := []rune(s); len(r) > 100 {
		s = string(r[:100]) + "..."
	}
	return s
}

// Whether a mod brings a game core for this system: a program, not a script. (CvGameCoreDLL.dll by that
// name alone is the original game's, of 32 bits, which is not loaded here)
func hasCore(mod string) bool { return coreIn(mod) != "" }

func coreIn(mod string) string {
	kind := map[string]string{"windows": ".dll", "darwin": ".dylib"}[runtime.GOOS]
	if kind == "" {
		kind = ".so"
	}
	list, _ := os.ReadDir(filepath.Join(mod, "Assets"))
	for _, e := range list {
		if name := strings.ToLower(e.Name()); strings.HasSuffix(name, kind) && name != "cvgamecoredll.dll" {
			return e.Name()
		}
	}
	return ""
}

// The mod's own game core for this system, by the name the game loads it by (CvGameCoreDLL-x64.dll,
// libCvGameCoreDLL-arm64.dylib): apps/oc4core/main.cpp, modCoreFile.
func coreFile() string {
	name := "CvGameCoreDLL-" + strings.Replace(runtime.GOARCH, "amd64", "x64", 1)
	switch runtime.GOOS {
	case "windows":
		return name + ".dll"
	case "darwin":
		return "lib" + name + ".dylib"
	}
	return "lib" + name + ".so"
}

// A mod with the original game's 32-bit core and none for this system (as src/mods/ModList.cpp,
// needs64BitCore): the game plays it on its own core, which the mod's files were not made for.
func only32BitCore(mod string) bool {
	there := func(name string) bool {
		info, err := os.Stat(filepath.Join(mod, "Assets", name))
		return err == nil && info.Mode().IsRegular()
	}
	return mod != "" && there("CvGameCoreDLL.dll") && !there(coreFile())
}

const wrongCore = "it brings its own game rules, made for the original 32-bit game. OpenCiv4 needs a 64-bit version of them, and this copy has none."

// Said each time the player goes over to such a mod: easily forgotten, and then the game crashes for no
// reason they know. Once they play it anyway it may start again (a save, a permission) without a word.
func (s *starter) warn(mod string) bool {
	key := "32-bit " + mod
	if !s.askAnewWith(key, "The mod "+modName(mod)+" will probably not work: "+wrongCore+"\n\nPlay anyway?", playAnyway, goBack) {
		return false
	}
	// (a yes does not use up the questions: the player may come back to the mod as often as they like)
	delete(s.again, key)
	s.questions--
	s.warned = mod
	return true
}

const playAnyway, goBack = "Play anyway", "Go back"

func allowedFolders(r record) []string {
	var out []string
	for folder, yes := range r.May {
		if yes {
			out = append(out, folder)
		}
	}
	sort.Strings(out)
	return out
}

// The mod may be played: the player knows that it may not work, if so, and the mod is as they know it, or
// they say so now.
func (s *starter) admit(mod string) bool {
	state, r := look(mod)
	wrong := only32BitCore(mod)
	if state == modUnchanged {
		if wrong && s.warned != mod {
			if !s.warn(mod) {
				return false
			}
		} else if !wrong {
			s.warned = ""
		}
		s.settle(mod)
		return true
	}
	// (what is looked at now is what the player says yes to)
	name, text := modName(mod), ""
	since := r.Since
	r = record{Name: name, Since: today(), May: s.still(mod, r.May), Changes: r.Changes, Notes: r.Notes}
	if state == modNew {
		text = "OpenCiv4 does not know this mod:\n\n" + name + "\n\nIt plays locked in: it cannot reach your other files or the network."
		for _, e := range s.list {
			if e.target == filepath.Base(mod) {
				text += "\n\nA mod of this name is on OpenCiv4's list, but this copy was not installed from there. Install a Mod, in the menu, gets the listed one."
				break
			}
		}
	} else {
		text = "The files of this mod have changed since you allowed it (" + clean(since) + "):\n\n" + name + "\n\nDid you change or update it yourself? If not, say no and install it again."
		if may := allowedFolders(r); len(may) > 0 {
			text += "\n\nIt keeps its permission to save files in: " + clean(strings.Join(may, ", "))
		}
	}
	if hasCore(mod) {
		text += "\n\nIt has a game core of its own, which is a program and not only scripts."
	}
	// (asked with the rest: BUG saves settings from its first game on, and a yes given while that is
	// played opens the folder for the next one only)
	if _, said := r.May[settingsFolder]; !said {
		path := filepath.Join(mod, settingsFolder)
		if f, ok := grantableIn(mod, path); ok && f == path {
			r.May[settingsFolder] = true
			text += "\n\nIt will save its settings in its own folder " + settingsFolder + ". You can stop that on the Mods page."
		}
	}
	var err error
	if r.Files, err = fingerprint(mod, r.May, false); err != nil {
		say("%s: %v", mod, err)
		tell("The mod " + name + " cannot be read.\n\n" + clean(err.Error()))
		return false
	}
	ask, allow, refuse := "Play with it?", "Allow", "Don't allow"
	if wrong {
		text += "\n\nIt will probably not work: " + wrongCore
		ask, allow, refuse = "Play anyway?", playAnyway, goBack
	}
	if !s.askAnewWith("mod "+mod, text+"\n\n"+ask, allow, refuse) {
		return false
	}
	s.warned = ""
	if wrong {
		s.warned = mod
	}
	if err := keepRecord(mod, r); err != nil {
		say("the yes is not kept: %v", err)
	}
	s.settle(mod)
	return true
}

// The folders of these that may still be written in.
func (s *starter) still(mod string, may map[string]bool) map[string]bool {
	out := map[string]bool{}
	for folder, yes := range may {
		path := filepath.Join(mod, filepath.FromSlash(folder))
		if f, ok := grantableIn(mod, path); ok && f == path {
			out[folder] = yes
		}
	}
	return out
}

// The player's answer about a folder of a mod that is known and unchanged is kept with it.
func rememberFolder(mod, folder string, yes bool) error {
	state, r := look(mod)
	if state != modUnchanged {
		return errors.New("the mod's files have changed")
	}
	may := map[string]bool{folder: yes}
	for f, y := range r.May {
		if f != folder {
			may[f] = y
		}
	}
	if len(may) > mostFolders {
		return errors.New("too many folders")
	}
	files, err := fingerprint(mod, may, false)
	if err != nil {
		return err
	}
	r.Files, r.May = files, may
	return keepRecord(mod, r)
}
