package main

import (
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"time"
)

// What a game may ask for. Each request is a line, its parts apart by tabs; each gets one line back.
//
//	host <port> [here]     others may join by this port     yes, no, taken (here: friends on Tailscale alone)
//	join <address>         this host is to be reached       yes, no
//	tailscale ...          friends on Tailscale             link.go
//	folder <path> <fresh>  a mod wants to write there       now (it is started again), later, no
//	mods                   the mods there are               a list (modsPage)
//	allow <mod> <folder>   the Mods page: it may write      yes, no
//	forbid <mod> <folder>  ... and may not any more         yes, no (nobody is asked)
//	install <section>      a mod of OpenCiv4's list         yes or no, and why
//	installzip             one the player picks             yes or no, and why
//	update                 is there a newer OpenCiv4?        wait, no, newer <version>
//	updatenow              install it                      now (the game ends), no, no and why
//	report                 a zip of what went wrong        yes, no (its folder is opened, nothing is sent)
//	restart <options...>   it ends, and is to be started so  yes, no
//
// The second answer: the options the game is to be started with again.
func (s *starter) request(line string, args []string, d *doorman) (string, []string) {
	part := strings.Split(line, "\t")
	switch {
	case part[0] == "tailscale":
		return s.tailscale(part[1:], d), nil
	case part[0] == "host" && (len(part) == 2 || len(part) == 3 && part[2] == "here"):
		port, err := strconv.Atoi(part[1])
		if err != nil || port < 1024 || port > 65535 {
			return "no", nil
		}
		if len(part) == 3 {
			if !s.mayLink() {
				return "no", nil
			}
			return d.host(part[1], true), nil
		}
		if s.port == "" && !s.ask("host", "OpenCiv4 wants to let other players join your game.\n\nAllow it until you close OpenCiv4?") {
			return "no", nil
		}
		s.port = part[1]
		return d.host(part[1], false), nil
	case part[0] == "join" && len(part) == 2:
		if !address.MatchString(part[1]) {
			return "no", nil
		}
		if tailName(part[1]) && mayHaveLink() {
			if !s.mayLink() {
				return "no", nil
			}
			s.linkStatus(d) // (started again, if it has ended meanwhile)
			return d.order("friend", part[1], 10*time.Second), nil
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
		// (refused though it is open already: another start would not help)
		for _, g := range s.open {
			if g == folder {
				return "no", nil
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
	case part[0] == "mods" && len(part) == 1:
		return s.modsPage(), nil
	case part[0] == "allow" && len(part) == 3:
		return s.allowFolder(part[1], part[2]), nil
	case part[0] == "forbid" && len(part) == 3:
		return s.forbidFolder(part[1], part[2]), nil
	case part[0] == "install" && len(part) == 2:
		return s.install(part[1]), nil
	case part[0] == "installzip" && len(part) == 1:
		return s.installZip(), nil
	case part[0] == "update" && len(part) == 1:
		return s.newer.answer(), nil
	case part[0] == "updatenow" && len(part) == 1:
		return s.updateNow(), nil
	case part[0] == "report" && len(part) == 1:
		return s.report(), nil
	case part[0] == "restart":
		if next, why := s.restart(part[1:]); why == "" {
			if mod := valueOf(next, "--mod"); mod != "" && !s.admit(s.modFolder(mod)) {
				return "no", nil // (the game stays as it is)
			}
			return "yes", next
		} else {
			say("not started again: %s", why)
		}
	}
	return "no", nil
}

// The player lets the mod being played write in a folder, or has said so (or no) before.
func (s *starter) grant(folder string, now bool) bool {
	rel, err := filepath.Rel(s.mod, folder)
	if err != nil {
		return false
	}
	rel = filepath.ToSlash(rel)
	_, r := look(s.mod)
	if yes, ok := r.May[rel]; ok {
		return yes
	}
	if len(r.May) >= mostFolders {
		return false
	}
	text := "The mod " + modName(s.mod) + " wants to save files in this folder of its own:\n\n" + clean(rel) + "\n\nAllow it, as long as the mod stays the same? You can take it back on the Mods page."
	if !now {
		text += "\n\nThis game has started already, so a yes counts from the next one you load or start."
	}
	yes := s.ask("folder "+folder, text)
	if err := rememberFolder(s.mod, rel, yes); err != nil {
		say("%s: %v", s.mod, err)
		return false
	}
	return yes
}

// (a name, an IPv4 or an IPv6 address in brackets, and a port)
var address = regexp.MustCompile(`^(\[[0-9A-Fa-f:.]{2,45}\]|[0-9A-Za-z][0-9A-Za-z.-]{0,252})(:[0-9]{1,5})?$`)

// The player's answer, asked once: a game that keeps asking gets the same one, and after a few
// different questions no more are shown.
func (s *starter) ask(key, text string) bool { return s.askWith(key, text, "Allow", "Don't allow") }

func (s *starter) askWith(key, text, allow, refuse string) bool {
	if yes, ok := s.asked[key]; ok {
		return yes
	}
	if s.questions >= mostQuestions {
		return false
	}
	s.questions++
	yes := question(text, allow, refuse)
	say("asked (%s): %v", key, yes)
	s.asked[key] = yes
	return yes
}

const mostQuestions = 12

// A question about a mod, which the player may want to answer otherwise the next time: up to three times.
func (s *starter) askAnew(key, text string) bool {
	return s.askAnewWith(key, text, "Allow", "Don't allow")
}

func (s *starter) askAnewWith(key, text, allow, refuse string) bool {
	if s.again[key] >= 3 {
		return false
	}
	if s.again == nil {
		s.again = map[string]int{}
	}
	s.again[key]++
	delete(s.asked, key)
	yes := s.askWith(key, text, allow, refuse)
	delete(s.asked, key)
	return yes
}

func inside(path, folder string) bool {
	rel, err := filepath.Rel(folder, path)
	if err == nil && rel != ".." && !strings.HasPrefix(rel, ".."+string(filepath.Separator)) && !filepath.IsAbs(rel) {
		return true
	}
	// Spelled another way: "Beyond the Sword" where the folder is "beyond the sword", as Wine makes it and
	// macOS and Windows take for the same. Asked of the system, not guessed from the letters.
	at, err := os.Stat(folder)
	if err != nil {
		return false
	}
	for p := path; ; p = filepath.Dir(p) {
		if info, err := os.Stat(p); err == nil && os.SameFile(info, at) {
			return true
		}
		if p == filepath.Dir(p) {
			return false
		}
	}
}

// The same place, however it is spelled.
func same(a, b string) bool {
	if a == b {
		return true
	}
	x, err := os.Stat(a)
	y, err2 := os.Stat(b)
	return err == nil && err2 == nil && os.SameFile(x, y)
}

// A folder a mod may be given to write in: below its own, and with nothing in it that the game or the
// system would run.
func (s *starter) grantable(path string) (string, bool) { return grantableIn(s.mod, path) }

func grantableIn(mod, path string) (string, bool) {
	if mod == "" || !filepath.IsAbs(path) {
		return "", false
	}
	folder, err := filepath.EvalSymlinks(path)
	if err != nil || same(folder, mod) || !inside(folder, mod) {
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
		case "--play", "--menu", "--free-port", "--tailscale", "--no-heal":
			out = append(out, name)
		case "--host", "--humans", "--seat", "--ui-scale":
			if !take() || !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
		case "--resynced", "--away":
			if !take() || !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
			if !take() || !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, value)
		case "--turn-timer": // (-1: none)
			if !take() || value != "-1" && !number.MatchString(value) {
				return nil, name + " " + value
			}
			out = append(out, name, value)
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
			// (several, one after another by commas: a game to return to, which another player may host by now)
			if !take() || strings.Count(value, ",") > 20 {
				return nil, name + " " + value
			}
			for _, one := range strings.Split(value, ",") {
				if !address.MatchString(one) {
					return nil, name + " " + value
				}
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
		case "--civ4", "--python-home", "--log-dir", "--art":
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
		if r := real(root); !same(folder, r) && inside(folder, r) {
			return true
		}
	}
	for _, m := range s.knownMods() {
		if m.mod != "" && folder == s.modFolder(m.mod) {
			return true
		}
	}
	return false
}
