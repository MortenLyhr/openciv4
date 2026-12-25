package main

import (
	"os"
	"path/filepath"
	"strings"
)

// Documents/My Games/openciv4/mods.txt: the mods played here, one a line: name as saves have it
// ("Mods\Name\", empty for the game without one), its --mod, its program. The game's menu lists them and
// loads their saves with them. It names programs, so a locked-in game only reads it: this program keeps it.

type knownMod struct{ folder, mod, program string }

func (s *starter) modsFile() string { return filepath.Join(s.own(), "mods.txt") }

func (s *starter) knownMods() []knownMod {
	text, _ := os.ReadFile(s.modsFile())
	var out []knownMod
	for _, line := range strings.Split(string(text), "\n") {
		if p := strings.Split(strings.TrimRight(line, "\r"), "\t"); len(p) == 3 {
			out = append(out, knownMod{p[0], p[1], p[2]})
		}
	}
	return out
}

// The mod of these options is now one that was played (its program: this one's).
func (s *starter) rememberMod(args []string) {
	now := knownMod{"", valueOf(args, "--mod"), s.game}
	if now.mod != "" {
		now.folder = `Mods\` + filepath.Base(s.modFolder(now.mod)) + `\`
	}
	if strings.ContainsAny(now.mod, "\t\r\n") {
		return
	}
	text := ""
	for _, m := range s.knownMods() {
		if m == now {
			return
		}
		if !strings.EqualFold(m.folder, now.folder) {
			text += m.folder + "\t" + m.mod + "\t" + m.program + "\n"
		}
	}
	os.WriteFile(s.modsFile(), []byte(text+now.folder+"\t"+now.mod+"\t"+now.program+"\n"), 0o644)
}

// Started as a game is, with no options: its menu, with the mod played last when this program has only
// played mods (as the game does by itself).
func (s *starter) plainStart() []string {
	last, without := "", false
	for _, m := range s.knownMods() {
		if real(m.program) == s.game {
			last = m.mod
			without = without || m.mod == ""
		}
	}
	if last != "" && !without {
		return []string{"--menu", "--mod", last}
	}
	return []string{"--menu"}
}
