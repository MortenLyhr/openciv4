package main

import (
	"os"
	"path/filepath"
	"sort"
	"strings"
)

// The Mods page (python/oc4menu.py) draws what is told here. Taking a permission away is done at once;
// giving one is asked by this program, in a window of its own.

type modThere struct{ name, path string } // (the name as saves have it: Mods\Name\)

// The mods there are, as the game's menu lists them: OpenCiv4's folder, the game's, others played before;
// the first of one name counts.
func (s *starter) modsThere() []modThere {
	var out []modThere
	add := func(path string) {
		path = real(path)
		name := `Mods\` + filepath.Base(path) + `\`
		if info, err := os.Stat(filepath.Join(path, "Assets")); err != nil || !info.IsDir() {
			return
		}
		for _, m := range out {
			if strings.EqualFold(m.name, name) {
				return
			}
		}
		out = append(out, modThere{name, path})
	}
	for _, root := range []string{filepath.Join(s.own(), "Mods"), filepath.Join(s.civ4, "Beyond the Sword", "Mods")} {
		list, _ := os.ReadDir(root)
		for _, e := range list {
			if !strings.HasPrefix(e.Name(), ".") {
				add(filepath.Join(root, e.Name()))
			}
		}
	}
	for _, m := range s.knownMods() {
		if m.mod != "" {
			add(s.modFolder(m.mod))
		}
	}
	return out
}

// Everything the page shows, in one line: parts apart by 0x1e, their fields by 0x1f.
//
//	m <name> <new, unchanged, changed> <listed: 1> <loaded: 1> <version> <from> <since> <folder=1 or 0> ...
//	i <section> <label> <from> <ready, installed, update> <writes>
func (s *starter) modsPage() string {
	var parts []string
	state := map[string]string{}
	for _, m := range s.modsThere() {
		how, r := look(m.path)
		is := ""
		if r.Listed {
			is = "1"
		}
		loaded := ""
		if m.path == s.mod {
			loaded = "1"
		}
		fields := []string{"m", m.name, how, is, loaded, r.Version, r.From, r.Since}
		var may []string
		for folder, yes := range r.May {
			answer := "=0"
			if yes {
				answer = "=1"
			}
			may = append(may, folder+answer)
		}
		sort.Strings(may)
		if r.Listed && m.path == filepath.Join(real(filepath.Join(s.own(), "Mods")), filepath.Base(m.path)) {
			state[strings.ToLower(filepath.Base(m.path))] = how + " " + r.Zips
		}
		parts = append(parts, join(append(fields, may...)))
	}
	for _, e := range s.list {
		if e.part {
			continue
		}
		if e.art { // (no mod to be loaded, so not among those above)
			if how, r := look(filepath.Join(real(filepath.Join(s.own(), "Mods")), e.target)); r.Listed {
				state[strings.ToLower(e.target)] = how + " " + r.Zips
			}
		}
		now := "ready"
		if was, ok := state[strings.ToLower(e.target)]; ok {
			if now = "update"; was == modUnchanged+" "+s.sums(e) {
				now = "installed"
			} else if strings.HasPrefix(was, modChanged) {
				now = "ready"
			}
		}
		parts = append(parts, join([]string{"i", e.section, e.label(), s.sites(e), now, e.writes}))
	}
	return strings.Join(parts, "\x1e")
}

func join(fields []string) string {
	for i := range fields {
		fields[i] = clean(fields[i])
	}
	return strings.Join(fields, "\x1f")
}

func (s *starter) modNamed(name string) string {
	for _, m := range s.modsThere() {
		if clean(m.name) == name {
			return m.path
		}
	}
	return ""
}

func (s *starter) allowFolder(name, folder string) string {
	mod := s.modNamed(name)
	state, r := look(mod)
	if yes, ok := r.May[folder]; mod == "" || !ok || state != modUnchanged {
		return "no"
	} else if yes {
		return "yes"
	}
	if !s.askAnew("allow "+mod+" "+folder, "Allow the mod "+modName(mod)+" to save files in this folder of its own?\n\n"+clean(folder)) {
		return "no"
	}
	return kept(rememberFolder(mod, folder, true))
}

func (s *starter) forbidFolder(name, folder string) string {
	mod := s.modNamed(name)
	if _, r := look(mod); mod == "" || !r.May[folder] {
		return "no"
	}
	return kept(rememberFolder(mod, folder, false))
}

func kept(err error) string {
	if err != nil {
		say("%v", err)
		return "no"
	}
	return "yes"
}
