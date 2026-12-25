package main

import (
	"os"
	"path/filepath"
	"strings"
)

// Linux: not locked in yet. The player is told, and decides.
var agreed bool

func startGame(may allowed, args []string, files []*os.File) (*child, error) {
	if !agreed && !question("OpenCiv4 cannot be locked in on this computer yet: a harmful save or player could reach your files.\n\nPlay without that protection?", "Allow", "Don't allow") {
		return nil, os.ErrPermission
	}
	agreed = true
	env := environment("OC4_DOOR=3,4", "OC4_STARTER=5,6", "OC4_DOCUMENTS="+may.documents, "OC4_RELEASE="+may.release)
	return launch(env, files, filepath.Dir(may.program), append([]string{may.program}, args...)...)
}

func gameLibraries(program string) []string { return nil }

func startDoor(address string, files []*os.File) (*child, error) {
	me, err := os.Executable()
	if err != nil {
		return nil, err
	}
	return launch(environment(), files, "/", me, "door", linkFolder())
}

func startHelper(program, folder string, args []string, here bool) error {
	return launchApart(append([]string{program}, args...)...)
}

func openPage(page string) { show("xdg-open", page) }

func openFolder(folder string) { show("xdg-open", folder) }

func systemVersion() string {
	text, _ := os.ReadFile("/etc/os-release")
	for _, line := range strings.Split(string(text), "\n") {
		if name, ok := strings.CutPrefix(line, "PRETTY_NAME="); ok {
			return strings.Trim(name, `"`)
		}
	}
	return "Linux"
}
