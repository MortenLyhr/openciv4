package main

import (
	"encoding/json"
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"slices"
	"strings"
)

type named struct {
	Type string `json:"type"`
	Name string `json:"name"`
}

// What a game can be made with, as the game itself says it (oc4core --server-lists).
type lists struct {
	Civs []struct {
		named
		Leaders []named `json:"leaders"`
	} `json:"civs"`
	Maps         []string `json:"maps"`
	Sizes        []named  `json:"sizes"`
	Speeds       []named  `json:"speeds"`
	Difficulties []named  `json:"difficulties"`
	Timers       []named  `json:"timers"`
}

type mod struct {
	Name   string `json:"name"` // (its folder's; empty: the game without a mod)
	Label  string `json:"label"`
	Page   string `json:"page"` // the page of the browser version that has its game core
	Lists  lists  `json:"lists"`
	folder string
}

// The mods the browser version has packed (packs/packs.json) and that are in the server's folder as well: both sides play
// with their own copy, and the game refuses a player whose copy is another.
func readMods(data, program, civ4, folder, web string) ([]*mod, error) {
	all := []*mod{{Label: "Beyond the Sword"}}
	var packs struct{ Mods []mod }
	if b, err := os.ReadFile(filepath.Join(web, "packs", "packs.json")); err == nil && folder != "" {
		if err := json.Unmarshal(b, &packs); err != nil {
			return nil, err
		}
	}
	for _, m := range packs.Mods {
		at := filepath.Join(folder, filepath.Base(m.Name))
		if about, err := os.Stat(filepath.Join(at, "Assets")); err != nil || !about.IsDir() {
			fmt.Printf("%s is packed for the browser, but not in %s: it cannot be played here\n", m.Name, folder)
			continue
		}
		m.folder = at
		all = append(all, &m)
	}
	for _, m := range all {
		args := []string{"--civ4", civ4, "--server-lists"}
		if m.folder != "" {
			args = append(args, "--mod", m.folder)
		}
		c := exec.Command(program, args...)
		c.Env = append(os.Environ(), "OC4_DOCUMENTS="+filepath.Join(data, "documents"), "OC4_UNLOCKED=1", "SDL_MAC_BACKGROUND_APP=1")
		out, err := c.Output()
		found := false
		for line := range strings.Lines(string(out)) {
			if text, is := strings.CutPrefix(line, "server-lists "); is {
				found = json.Unmarshal([]byte(text), &m.Lists) == nil
			}
		}
		if err != nil || !found {
			return nil, fmt.Errorf("%s does not start: %v\n%s", m.Label, err, last(out))
		}
		m.Lists.Maps = slices.DeleteFunc(m.Lists.Maps, func(name string) bool { return name == "aDebugMap" })
	}
	return all, nil
}

func last(out []byte) string {
	lines := strings.Split(strings.TrimSpace(string(out)), "\n")
	return strings.Join(lines[max(0, len(lines)-5):], "\n")
}

func has(list []named, what string) bool {
	return slices.ContainsFunc(list, func(n named) bool { return n.Type == what })
}

func (m *mod) leads(leader, civ string) bool {
	if m != nil {
		for _, c := range m.Lists.Civs {
			if c.Type == civ {
				return has(c.Leaders, leader)
			}
		}
	}
	return false
}
