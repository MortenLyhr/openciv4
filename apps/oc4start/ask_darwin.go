package main

import (
	"os"
	"os/exec"
	"strings"
)

// The player's yes or no, in a window of the system's. (OC4_START_ANSWER=yes|no answers for tests: it is
// this program's environment, which the game cannot change.)
func question(text string) bool {
	if a := os.Getenv("OC4_START_ANSWER"); a != "" {
		return a == "yes"
	}
	out, err := exec.Command("/usr/bin/osascript", "-e", `on run argv
tell me to activate
display dialog (item 1 of argv) with title "OpenCiv4" buttons {"Allow", "Don't allow"} default button "Don't allow" with icon caution giving up after 180
end run`, text).Output()
	return err == nil && strings.Contains(string(out), "button returned:Allow,")
}

func tell(text string) {
	if os.Getenv("OC4_START_ANSWER") != "" {
		return
	}
	exec.Command("/usr/bin/osascript", "-e", `on run argv
display dialog (item 1 of argv) with title "OpenCiv4" buttons {"OK"} default button "OK" with icon stop giving up after 60
end run`, text).Run()
}
