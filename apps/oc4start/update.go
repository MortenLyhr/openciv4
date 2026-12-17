package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync"
)

// A newer OpenCiv4. The game has no network and cannot change its own program, so this one looks for it,
// by starting the game's program with nothing but --update-check or --update-for (apps/oc4core/Updates.h):
// not locked in, but also told nothing that came from a game.

type newer struct {
	mu      sync.Mutex
	looking bool
	version string
}

var versionText = regexp.MustCompile(`^[0-9][0-9A-Za-z.+-]{0,60}$`)

// (a release only, and only when the menu comes up)
func (s *starter) lookForNewer() {
	menu := false
	for _, a := range s.first {
		menu = menu || a == "--menu"
	}
	if s.release == "" || !menu {
		return
	}
	s.newer.looking = true
	go func() {
		cmd := exec.Command(s.game, "--update-check")
		quiet(cmd)
		out, _ := cmd.Output()
		found := ""
		for _, line := range strings.Split(string(out), "\n") {
			if v, ok := strings.CutPrefix(strings.TrimRight(line, "\r"), "newer\t"); ok && versionText.MatchString(v) {
				found = v
			}
		}
		s.newer.mu.Lock()
		s.newer.looking, s.newer.version = false, found
		s.newer.mu.Unlock()
	}()
}

func (n *newer) answer() string {
	n.mu.Lock()
	defer n.mu.Unlock()
	switch {
	case n.looking:
		return "wait"
	case n.version != "":
		return "newer " + n.version
	}
	return "no"
}

// "now": it is downloaded, and put in place as soon as this program has ended; then OpenCiv4 starts again.
func (s *starter) updateNow() string {
	version, ok := strings.CutPrefix(s.newer.answer(), "newer ")
	if !ok {
		return "no"
	}
	if !s.askAnew("update", "Install OpenCiv4 "+version+" now?\n\nOpenCiv4 closes and starts again. Save and close your other OpenCiv4 games first.") {
		return "no"
	}
	cmd := exec.Command(s.game, "--update-for", strconv.Itoa(os.Getpid()))
	quiet(cmd)
	// (a file, not a link to this program: the installer it starts keeps it open, and waits for this one to end)
	if log, err := os.Create(filepath.Join(filepath.Dir(notesFile()), "update.log")); err == nil {
		defer log.Close()
		cmd.Stdout, cmd.Stderr = log, log
	}
	if err := cmd.Run(); err != nil {
		say("update: %v", err)
		return "no The update could not be installed. Try again later."
	}
	return "now"
}

// The installer (Velopack) starts the program it has installed or is about to remove, with a word about it: the
// game's program knows the answer.
func installerAsks(args []string) int {
	game, err := besideMe()
	if err != nil {
		return 1
	}
	cmd := exec.Command(game, args...)
	quiet(cmd)
	cmd.Run()
	if cmd.ProcessState == nil {
		return 1
	}
	return cmd.ProcessState.ExitCode()
}

// A page for the player to see. (Not in tests.)
func show(program string, args ...string) {
	if os.Getenv("OC4_START_ANSWER") != "" {
		return
	}
	cmd := exec.Command(program, args...)
	quiet(cmd)
	if err := cmd.Start(); err != nil {
		say("%s: %v", program, err)
		return
	}
	go cmd.Wait()
}
