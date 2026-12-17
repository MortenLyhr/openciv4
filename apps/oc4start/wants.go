package main

import (
	"bufio"
	"os"
	"path/filepath"
	"strings"
)

// The folders mods have wanted to write in, so that the player is asked before the next game with the
// mod starts, when a yes still helps. Only the wish is kept, never the answer: each time OpenCiv4 is
// started the player decides again. The file is where no game can write.
// (OC4_START_NOTES: another file, for tests)

func wantsFile() string {
	if p := os.Getenv("OC4_START_NOTES"); p != "" {
		return p
	}
	folder, err := os.UserConfigDir()
	if err != nil {
		return ""
	}
	return filepath.Join(folder, "OpenCiv4", "mods-want.txt")
}

func wants(mod string) []string {
	f, err := os.Open(wantsFile())
	if err != nil {
		return nil
	}
	defer f.Close()
	var out []string
	for r := bufio.NewScanner(f); r.Scan() && len(out) < 3; {
		if m, folder, ok := strings.Cut(r.Text(), "\t"); ok && m == mod {
			out = append(out, folder)
		}
	}
	return out
}

func rememberWant(mod, folder string) {
	path := wantsFile()
	if known := wants(mod); path == "" || len(known) >= 3 || strings.ContainsAny(mod+folder, "\t\r\n") {
		return
	} else {
		for _, k := range known {
			if k == folder {
				return
			}
		}
	}
	os.MkdirAll(filepath.Dir(path), 0o700)
	if f, err := os.OpenFile(path, os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o600); err == nil {
		defer f.Close()
		f.WriteString(mod + "\t" + folder + "\n")
	}
}
