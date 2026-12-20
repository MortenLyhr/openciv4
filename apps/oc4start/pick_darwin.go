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
	out, err := exec.Command("/usr/bin/osascript", "-e", `tell me to activate
POSIX path of (choose file with prompt "Choose a mod's zip file" of type {"zip", "public.zip-archive"})`).Output()
	if err != nil {
		return ""
	}
	return strings.TrimRight(string(out), "\n")
}

// The folder of Beyond the Sword, "" none. (OC4_START_PICK_FOLDER: this one, for tests)
func pickFolder() string {
	if p, ok := os.LookupEnv("OC4_START_PICK_FOLDER"); ok {
		return p
	}
	out, err := exec.Command("/usr/bin/osascript", "-e", `tell me to activate
POSIX path of (choose folder with prompt "Choose the folder of Civilization IV: Beyond the Sword" with showing package contents)`).Output()
	if err != nil {
		return ""
	}
	return strings.TrimRight(string(out), "\n")
}

func ownRights(mod string) error { return nil }
