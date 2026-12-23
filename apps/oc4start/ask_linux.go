package main

import (
	"os"
	"os/exec"
)

// The player's yes or no, by the desktop's own dialog program; without one the answer is no.
// (OC4_START_ANSWER=yes|no answers for tests: it is this program's environment, which the game cannot change.)
func question(text, yes, no string) bool {
	if a := os.Getenv("OC4_START_ANSWER"); a != "" {
		return a == "yes"
	}
	if p, err := exec.LookPath("zenity"); err == nil {
		return exec.Command(p, "--question", "--no-markup", "--default-cancel", "--title=OpenCiv4", "--ok-label="+yes, "--cancel-label="+no, "--text="+text).Run() == nil
	}
	if p, err := exec.LookPath("kdialog"); err == nil {
		return exec.Command(p, "--title", "OpenCiv4", "--yes-label", yes, "--no-label", no, "--warningyesno", text).Run() == nil
	}
	return false
}

func tell(text string) {
	if os.Getenv("OC4_START_ANSWER") != "" {
		return
	}
	if p, err := exec.LookPath("zenity"); err == nil {
		exec.Command(p, "--info", "--no-markup", "--title=OpenCiv4", "--text="+text).Run()
	} else if p, err := exec.LookPath("kdialog"); err == nil {
		exec.Command(p, "--title", "OpenCiv4", "--msgbox", text).Run()
	}
}
