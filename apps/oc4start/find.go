package main

import (
	"errors"
	"os"
	"path/filepath"
	"strings"
)

// Where Beyond the Sword is, when the game's program does not find it: the folder the player chose before, or
// chooses now. It is kept beside the mods' records, where no game can write.

func civ4File() string {
	p := notesFile()
	if p == "" {
		return ""
	}
	return filepath.Join(filepath.Dir(p), "civ4-folder.txt")
}

// The folder that holds Assets and Beyond the Sword: the one given, the one around it (its Beyond the Sword
// folder was chosen) or the Civ4 folder in it (as GOG has it). Nothing else is ever taken: the game may read it.
func civ4Root(folder string) string {
	if folder == "" || !filepath.IsAbs(folder) {
		return ""
	}
	isFolder := func(p ...string) bool {
		info, err := os.Stat(filepath.Join(p...))
		return err == nil && info.IsDir()
	}
	for _, p := range []string{folder, filepath.Dir(folder), filepath.Join(folder, "Civ4"), filepath.Join(folder, "game", "Civ4")} {
		if isFolder(p, "Assets") && isFolder(p, "Beyond the Sword", "Assets") {
			return real(p)
		}
	}
	return ""
}

func (s *starter) findCiv4(hint string) (map[string]string, error) {
	kept, _ := os.ReadFile(civ4File())
	root := civ4Root(strings.TrimSpace(string(kept)))
	if root == "" {
		if hint != "" {
			hint = "\n\n" + hint + "."
		}
		tell("OpenCiv4 needs Civilization IV: Beyond the Sword, and did not find it on this computer." + hint + "\n\nChoose its folder in the next window.")
		for try := 0; root == "" && try < 3; try++ {
			folder := pickFolder()
			if folder == "" {
				break
			}
			if root = civ4Root(real(folder)); root == "" {
				tell("Beyond the Sword is not in this folder:\n\n" + clean(folder) + "\n\nChoose the one that holds the folders Assets and Beyond the Sword.")
			}
		}
		if root == "" {
			return nil, errors.New("Civilization IV: Beyond the Sword was not found.")
		}
		os.MkdirAll(filepath.Dir(civ4File()), 0o700)
		if err := os.WriteFile(civ4File(), []byte(root+"\n"), 0o600); err != nil {
			say("the folder is not kept: %v", err)
		}
	}
	s.first = append(s.first, "--civ4", root)
	return s.where()
}
