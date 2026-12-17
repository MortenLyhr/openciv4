package main

import (
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
)

// What a game may ask for. Each request is a line, its parts apart by tabs; each gets one line back.
//
//	host <port>            others may join by this port     yes, no, taken
//	join <address>         this host is to be reached       yes, no
//	folder <path> <fresh>  a mod wants to write there       now (it is started again), later, no
//	restart <options...>   it ends, and is to be started so  yes, no
//
// The second answer: the options the game is to be started with again.
func (s *starter) request(line string, args []string, d *doorman) (string, []string) {
	part := strings.Split(line, "\t")
	switch {
	case part[0] == "host" && len(part) == 2:
		port, err := strconv.Atoi(part[1])
		if err != nil || port < 1024 || port > 65535 {
			return "no", nil
		}
		if s.port == "" && !s.ask("host", "OpenCiv4 wants to let other players join your game.\n\nAllow it until you close OpenCiv4?") {
			return "no", nil
		}
		s.port = part[1]
		return d.host(part[1]), nil
	case part[0] == "join" && len(part) == 2:
		if !address.MatchString(part[1]) {
			return "no", nil
		}
		if !s.ask("join "+part[1], "OpenCiv4 wants to join a game at this address:\n\n"+part[1]+"\n\nAllow it? Only say yes if you chose this address yourself.") {
			return "no", nil
		}
		return d.join(part[1]), nil
	case part[0] == "folder" && len(part) == 3:
		folder, ok := s.grantable(part[1])
		if !ok {
			say("refused without a question: writing in %q", part[1])
			return "no", nil
		}
		rememberWant(s.mod, folder)
		// (refused though it is open already: another start would not help)
		for _, g := range s.granted {
			if g == folder {
				return "later", nil
			}
		}
		fresh := part[2] == "1"
		if !s.grant(folder, fresh) {
			return "no", nil
		}
		if fresh {
			return "now", args
		}
		return "later", nil
	case part[0] == "restart":
		if next, why := s.restart(part[1:]); why == "" {
			return "yes", next
		} else {
			say("not started again: %s", why)
		}
	}
	return "no", nil
}

// The player lets a mod write in a folder, or has already.
func (s *starter) grant(folder string, now bool) bool {
	for _, g := range s.granted {
		if g == folder {
			return true
		}
	}
	name, _ := filepath.Rel(filepath.Dir(s.mod), folder)
	text := "The mod " + filepath.Base(s.mod) + " wants to save files in this folder of its own:\n\n" + name + "\n\nAllow it until you close OpenCiv4?"
	if !now {
		text += "\n\nIt helps from the next game you load or start on. The next time you start OpenCiv4 you are asked before the game."
	}
	if !s.ask("folder "+folder, text) {
		return false
	}
	s.granted = append(s.granted, folder)
	return true
}

// (a name, an IPv4 or an IPv6 address in brackets, and a port)
var address = regexp.MustCompile(`^(\[[0-9A-Fa-f:.]{2,45}\]|[0-9A-Za-z][0-9A-Za-z.-]{0,252})(:[0-9]{1,5})?$`)

// The player's answer, asked once: a game that keeps asking gets the same one, and after a few
// different questions no more are shown.
func (s *starter) ask(key, text string) bool {
	if yes, ok := s.asked[key]; ok {
		return yes
	}
	if s.questions >= 8 {
		return false
	}
	s.questions++
	yes := question(text)
	say("asked (%s): %v", key, yes)
	s.asked[key] = yes
	return yes
}

func inside(path, folder string) bool {
	rel, err := filepath.Rel(folder, path)
	return err == nil && rel != ".." && !strings.HasPrefix(rel, ".."+string(filepath.Separator)) && !filepath.IsAbs(rel)
}

// A folder a mod may be given to write in: below its own, and with nothing in it that the game or the
// system would run.
func (s *starter) grantable(path string) (string, bool) {
	if s.mod == "" || !filepath.IsAbs(path) {
		return "", false
	}
	folder, err := filepath.EvalSymlinks(path)
	if err != nil || folder == s.mod || !inside(folder, s.mod) {
		return "", false
	}
	if info, err := os.Stat(folder); err != nil || !info.IsDir() {
		return "", false
	}
	for _, p := range strings.Split(filepath.ToSlash(folder), "/") {
		if strings.EqualFold(p, "Assets") {
			return "", false
		}
	}
	plain, n := true, 0
	err = filepath.WalkDir(folder, func(p string, e os.DirEntry, err error) error {
		n++
		if err != nil || n > 5000 || !e.IsDir() && !e.Type().IsRegular() {
			plain = false
			return filepath.SkipAll
		}
		switch strings.ToLower(filepath.Ext(p)) {
		case ".py", ".pyc", ".pyo", ".pyd", ".dll", ".exe", ".dylib", ".so", ".bat", ".cmd", ".sh", ".lnk":
			plain = false
			return filepath.SkipAll
		}
		return nil
	})
	return folder, err == nil && plain
}

// The options a game may be started again with, from the ones it asks for. The files and folders it is
// let into follow from them, so each is checked.
func (s *starter) restart(want []string) ([]string, string) {
	number := regexp.MustCompile(`^[0-9]{1,6}$`)
	word := regexp.MustCompile(`^[a-z]{1,20}$`)
	size := regexp.MustCompile(`^[0-9]{2,5}x[0-9]{2,5}$`)
	var out []string
	for i := 0; i < len(want); i++ {
		name := want[i]
		value := ""
		take := func() bool {
			if i+1 < len(want) {
				i++
				value = want[i]
				return true
			}
			return false
		}
		switch name {
		case "--play", "--menu", "--free-port":
			out = append(out, name)
		case "--host", "--humans", "--seat", "--ui-scale":
			if !take() || !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--resynced":
			if !take() || !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
			if !take() || !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, value)
		case "--menu-page":
			if !take() || !word.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--view-size":
			if !take() || !size.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--join", "--menu-join":
			// (whether it may be reached is asked when the game wants to)
			if !take() || !address.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--load":
			if !take() || !s.isSave(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--mod":
			if !take() || !s.isMod(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--civ4", "--python-home", "--log-dir":
			take() // (this program's own to say: the same as before)
		default:
			return nil, name
		}
	}
	if d := valueOf(s.first, "--log-dir"); d != "" {
		out = append(out, "--log-dir", d)
	}
	// (a test's window and time stay the test's)
	for _, name := range []string{"--view-seconds", "--screenshot", "--keys"} {
		if v := valueOf(s.first, name); v != "" {
			out = append(out, name, v)
		}
	}
	return out, ""
}

func (s *starter) isSave(path string) bool {
	if !filepath.IsAbs(path) {
		return false
	}
	r := real(path)
	if first := valueOf(s.first, "--load"); first != "" && r == real(first) {
		return true
	}
	if !inside(r, filepath.Join(s.own(), "Saves")) && !inside(r, filepath.Join(s.original(), "Saves")) {
		return false
	}
	info, err := os.Stat(r)
	return err == nil && info.Mode().IsRegular()
}

// A mod that is installed, was played before (mods.txt, which a game cannot write) or is the one the
// player started this program with: a game must not get any folder of the computer read by calling it a mod.
func (s *starter) isMod(mod string) bool {
	folder := s.modFolder(mod)
	if info, err := os.Stat(filepath.Join(folder, "Assets")); err != nil || !info.IsDir() {
		return false
	}
	if first := valueOf(s.first, "--mod"); first != "" && folder == s.modFolder(first) {
		return true
	}
	for _, root := range []string{filepath.Join(s.civ4, "Beyond the Sword", "Mods"), filepath.Join(s.own(), "Mods"), filepath.Join(s.original(), "Mods"), filepath.Join(s.original(), "MODS")} {
		if r := real(root); folder != r && inside(folder, r) {
			return true
		}
	}
	known, _ := os.ReadFile(filepath.Join(s.own(), "mods.txt"))
	for _, line := range strings.Split(string(known), "\n") {
		if part := strings.Split(strings.TrimRight(line, "\r"), "\t"); len(part) == 3 && part[1] != "" && folder == s.modFolder(part[1]) {
			return true
		}
	}
	return false
}
