package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// A mod with only the original's 32-bit game core is played after a warning, each time the player goes over to it.
func TestWrongCore(t *testing.T) {
	s, top := set(t)
	good := s.mod
	if only32BitCore(good) || only32BitCore("") {
		t.Error("a mod with no core of its own is warned about")
	}
	com := filepath.Join(top, "civ4/Beyond the Sword/Mods/Old/Assets")
	os.MkdirAll(com, 0o755)
	os.WriteFile(filepath.Join(com, "CvGameCoreDLL.dll"), []byte("32"), 0o644)
	old := s.modFolder("Mods/Old")
	if !only32BitCore(old) {
		t.Fatal("not noticed")
	}
	answer := func(a string) { t.Setenv("OC4_START_ANSWER", a) }
	admit := func(mod string, want bool, questions int) {
		t.Helper()
		s.questions = 0
		was := s.again["mod "+mod] + s.again["32-bit "+mod]
		got := s.admit(mod)
		if got != want || s.questions != questions {
			t.Errorf("%s: %v, %d questions (asked before: %d)", filepath.Base(mod), got, s.questions, was)
		}
	}
	// New: one window for both, and a no is no yes to the mod.
	answer("no")
	admit(old, false, 1)
	if s.warned != "" {
		t.Error("a no counts as a yes")
	}
	answer("yes")
	admit(old, true, 1)
	// It starts again while it is played: not a word.
	answer("no")
	admit(old, true, 0)
	// Another in between: said again. A yes is not counted, so more than three times.
	for i := 0; i < 5; i++ {
		answer("no")
		admit(good, true, 0)
		answer("yes")
		admit(old, true, 0)
		if s.warned != old {
			t.Fatal("not asked")
		}
	}
	answer("no")
	admit(good, true, 0)
	admit(old, false, 1) // (known and unchanged, and still warned about)
	// Turned down while another plays: that one goes on as it was.
	s.warned = good
	admit(old, false, 1)
	if s.warned != good {
		t.Error("the mod being played is asked about again")
	}
	// What is said after a crash.
	if a := crashText(old); !strings.Contains(a, "Old") || !strings.Contains(a, "64-bit") || strings.Contains(a, "Report a Problem") {
		t.Error(a)
	}
	for _, mod := range []string{"", good} {
		if a := crashText(mod); strings.Contains(a, "64-bit") || !strings.Contains(a, "Report a Problem") {
			t.Error(a)
		}
	}
	// With this system's core beside it all is well.
	os.WriteFile(filepath.Join(com, coreFile()), []byte("64"), 0o644)
	if coreFile() != testCore || only32BitCore(old) {
		t.Error("warned about a mod with a core for this system:", coreFile())
	}
}
