package main

import (
	"encoding/json"
	"errors"
	"os"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"unicode"
)

type named struct {
	Type string `json:"type"`
	Name string `json:"name"`
}

type civ struct {
	named
	Leaders []named `json:"leaders"`
}

// What a game can be made with. The game says it (oc4core --server-lists), in the browser of who makes one: the server has
// none of the game's files. It is kept with the game, for the others to choose their leaders from.
type lists struct {
	Civs         []civ    `json:"civs"`
	Maps         []string `json:"maps"`
	Sizes        []named  `json:"sizes"`
	Speeds       []named  `json:"speeds"`
	Difficulties []named  `json:"difficulties"`
	Timers       []named  `json:"timers"`
}

type mod struct {
	Name  string `json:"name"` // (empty: the game without a mod)
	Label string `json:"label"`
	Page  string `json:"page"`          // the page of the browser version that has its game core
	Sum   string `json:"sum,omitempty"` // (of its pack: two pages with the same one have the same mod)
}

// The mods the browser version has packed (packs/packs.json).
func readMods(web string) ([]*mod, error) {
	all := []*mod{{Label: "Beyond the Sword"}}
	b, err := os.ReadFile(filepath.Join(web, "packs", "packs.json"))
	if errors.Is(err, os.ErrNotExist) {
		return all, nil
	}
	var packs struct{ Mods []*mod }
	if err == nil {
		err = json.Unmarshal(b, &packs)
	}
	return append(all, packs.Mods...), err
}

func has(list []named, what string) bool {
	return slices.ContainsFunc(list, func(n named) bool { return n.Type == what })
}

func (l *lists) leads(leader, of string) bool {
	return slices.ContainsFunc(l.Civs, func(c civ) bool { return c.Type == of && has(c.Leaders, leader) })
}

// (both go onto the command line of who hosts, a line each: nothing that could be more than a name)
var (
	typeWord = regexp.MustCompile(`^[A-Z][A-Z0-9_]{0,79}$`)
	mapWord  = regexp.MustCompile(`^[\p{L}\p{N}_][\p{L}\p{N}_ .'()+-]{0,79}$`)
)

// Lists come from a player: they are names, and not many.
func (l *lists) fit() bool {
	text := func(s string) bool { return len(s) <= 120 && !strings.ContainsFunc(s, unicode.IsControl) }
	names := func(list []named, most int) bool {
		return len(list) <= most && !slices.ContainsFunc(list, func(n named) bool { return !typeWord.MatchString(n.Type) || !text(n.Name) })
	}
	for _, c := range l.Civs {
		if !typeWord.MatchString(c.Type) || !text(c.Name) || !names(c.Leaders, 100) {
			return false
		}
	}
	for _, m := range l.Maps {
		if !mapWord.MatchString(m) {
			return false
		}
	}
	return len(l.Civs) <= 200 && len(l.Maps) <= 300 && names(l.Sizes, 40) && names(l.Speeds, 40) && names(l.Difficulties, 40) && names(l.Timers, 40)
}
