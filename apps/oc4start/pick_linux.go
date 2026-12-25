package main

import (
	"os"
	"os/exec"
	"strings"
)

// A zip the player picks, "" none. (OC4_START_PICK: this one, for tests)
func pickZip() string {
	if p, ok := os.LookupEnv("OC4_START_PICK"); ok {
		return p
	}
	return dialog([]string{"zenity", "--file-selection", "--title=Choose a mod's zip file", "--file-filter=*.zip"}, []string{"kdialog", "--getopenfilename", ".", "*.zip"})
}

// The folder of Beyond the Sword, "" none. (OC4_START_PICK_FOLDER: this one, for tests)
func pickFolder() string {
	if p, ok := os.LookupEnv("OC4_START_PICK_FOLDER"); ok {
		return p
	}
	return dialog([]string{"zenity", "--file-selection", "--directory", "--title=Choose the folder of Civilization IV: Beyond the Sword"}, []string{"kdialog", "--getexistingdirectory", "."})
}

// What the first of these programs there is says.
func dialog(lines ...[]string) string {
	for _, line := range lines {
		if p, err := exec.LookPath(line[0]); err == nil {
			out, err := exec.Command(p, line[1:]...).Output()
			if err != nil {
				return ""
			}
			return strings.TrimRight(string(out), "\n")
		}
	}
	return ""
}

func ownRights(mod string) error { return nil }

// (not locked in here yet, as the game)
func startUnpack(folder, strip string, files []*os.File) (*child, error) {
	me, err := os.Executable()
	if err != nil {
		return nil, err
	}
	return launch(environment(), files, "/", me, "unpack", folder, strip)
}
