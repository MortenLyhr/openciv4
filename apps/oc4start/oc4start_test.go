package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func set(t *testing.T) (*starter, string) {
	t.Setenv("OC4_START_ANSWER", "yes")
	top := real(t.TempDir())
	t.Setenv("OC4_START_NOTES", filepath.Join(top, "notes", "wants.txt"))
	s := &starter{asked: map[string]bool{}, civ4: filepath.Join(top, "civ4"), documents: filepath.Join(top, "docs")}
	for _, d := range []string{"civ4/Beyond the Sword/Mods/Good/Assets/Python", "civ4/Beyond the Sword/Mods/Good/UserSettings", "civ4/Beyond the Sword/Mods/Good/Tools",
		"docs/My Games/openciv4/Saves/multi", "docs/My Games/Beyond the Sword/Saves", "home/Assets", "home/.ssh"} {
		if err := os.MkdirAll(filepath.Join(top, d), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	for _, f := range []string{"docs/My Games/openciv4/Saves/multi/a.CivBeyondSwordSave", "home/secret", "civ4/Beyond the Sword/Mods/Good/Tools/run.py", "civ4/Beyond the Sword/Mods/Good/UserSettings/a.ini"} {
		os.WriteFile(filepath.Join(top, f), []byte("x"), 0o644)
	}
	s.mod = s.modFolder(`Mods/Good`)
	return s, top
}

func TestRestart(t *testing.T) {
	s, top := set(t)
	save := filepath.Join(top, "docs/My Games/openciv4/Saves/multi/a.CivBeyondSwordSave")
	os.Symlink(filepath.Join(top, "home/secret"), filepath.Join(top, "docs/My Games/openciv4/Saves/multi/link"))
	for want, ok := range map[string]bool{
		"--play\t--load\t" + save:                                                  true,
		"--play\t--host\t2056\t--humans\t3\t--load\t" + save:                       true,
		"--menu\t--menu-page\tmulti":                                               true,
		"--play\t--join\tfriend.example.ts.net:2056\t--seat\t1":                    true,
		"--mod\tMods/Good\t--menu":                                                 true,
		"--civ4\t" + filepath.Join(top, "home") + "\t--menu":                       true, // (left out, this program's own to say)
		"--play\t--load\t" + filepath.Join(top, "home/secret"):                     false,
		"--play\t--load\t" + filepath.Join(filepath.Dir(save), "link"):             false,
		"--play\t--load\t" + filepath.Dir(save) + "/../../../../../../home/secret": false,
		"--mod\t" + filepath.Join(top, "home") + "\t--menu":                        false,
		"--mod\tMods/../../../home\t--menu":                                        false,
		"--exec\t" + save:                                                          false,
		"--screenshot\t/tmp/x":                                                     false,
		"--menu\t--menu-page\t../x":                                                false,
		"--join\t-oProxyCommand=x":                                                 false,
		"--load":                                                                   false,
	} {
		next, why := s.restart(strings.Split(want, "\t"))
		if (why == "") != ok {
			t.Errorf("%q: %v (%s)", want, next, why)
		}
		if strings.Contains(strings.Join(next, " "), filepath.Join(top, "home")) {
			t.Errorf("%q let the game say its folder: %v", want, next)
		}
	}
}

func TestGrant(t *testing.T) {
	s, top := set(t)
	os.Symlink(filepath.Join(top, "home"), filepath.Join(s.mod, "way-out"))
	for path, ok := range map[string]bool{
		filepath.Join(s.mod, "UserSettings"):       true,
		s.mod:                                      false,
		filepath.Join(s.mod, "Assets"):             false,
		filepath.Join(s.mod, "Assets/Python"):      false,
		filepath.Join(s.mod, "Tools"):              false, // (scripts in it)
		filepath.Join(s.mod, "way-out"):            false,
		filepath.Join(s.mod, "way-out/.ssh"):       false,
		filepath.Join(s.mod, "UserSettings/../.."): false,
		filepath.Join(s.mod, "UserSettings/a.ini"): false,
		filepath.Join(top, "home/.ssh"):            false,
		"UserSettings":                             false,
	} {
		if folder, got := s.grantable(path); got != ok {
			t.Errorf("%q: %v %q", path, got, folder)
		}
	}
	if answer, next := s.request("folder\t"+filepath.Join(s.mod, "UserSettings")+"\t1", []string{"--menu"}, nil); answer != "now" || len(next) != 1 || len(s.granted) != 1 {
		t.Error(answer, next, s.granted)
	}
	if answer, next := s.request("folder\t"+filepath.Join(s.mod, "UserSettings")+"\t1", []string{"--menu"}, nil); answer != "later" || next != nil {
		t.Error("started again for ever:", answer)
	}
}

func TestQuestions(t *testing.T) {
	s, _ := set(t)
	t.Setenv("OC4_START_ANSWER", "no")
	for i := 0; i < 50; i++ {
		s.ask("join host"+string(rune('a'+i%26)), "x")
	}
	if s.questions != 8 {
		t.Error("questions shown:", s.questions)
	}
	for _, line := range []string{"", "host", "host\t80", "host\t99999", "host\tx", "join\t", "join\ta b", "join\thost:2056\textra", "shell\tls", "folder\t/\t1"} {
		if answer, next := s.request(line, nil, nil); answer != "no" || next != nil {
			t.Errorf("%q: %s", line, answer)
		}
	}
}

func TestCutter(t *testing.T) {
	ping, frame := []byte{1, 0, 0, 0, 6}, []byte{3, 0, 0, 0, 4, 9, 9}
	whole := append(append([]byte{}, ping...), frame...)
	c := cutter{fromHost: true}
	for _, b := range whole { // (however it is cut up on the way)
		if !c.pass([]byte{b}) {
			t.Fatal("a whole message refused")
		}
	}
	if !(&cutter{fromHost: true}).pass(whole) {
		t.Error("two at once refused")
	}
	for name, b := range map[string][]byte{"a player's frame": frame, "nothing in it": {0, 0, 0, 0, 1}, "too long": {1, 0, 2, 0, 3}, "a browser": []byte("GET / HTTP/1.1\r\n")} {
		if (&cutter{}).pass(b) {
			t.Error("passed:", name)
		}
	}
}

func TestEnvironment(t *testing.T) {
	t.Setenv("AWS_SECRET_ACCESS_KEY", "x")
	t.Setenv("OC4_START_ANSWER", "yes")
	t.Setenv("OC4_MP_LOG", "y")
	e := strings.Join(environment("OC4_DOOR=3,4"), "\n")
	if strings.Contains(e, "SECRET") || strings.Contains(e, "OC4_START_ANSWER") || !strings.Contains(e, "OC4_MP_LOG=y") || !strings.Contains(e, "OC4_DOOR=3,4") {
		t.Error(e)
	}
}

func TestSwapped(t *testing.T) {
	s, top := set(t)
	s.game = filepath.Join(top, "bin", "oc4core")
	save := filepath.Join(top, "docs/My Games/openciv4/Saves/multi/a.CivBeyondSwordSave")
	next, why := s.restart([]string{"--play", "--load", save})
	if why != "" {
		t.Fatal(why)
	}
	// (after the yes, a link to something else in its place)
	os.Remove(save)
	os.Symlink(filepath.Join(top, "home/secret"), save)
	may, err := s.allow(next)
	if err != nil {
		t.Fatal(err)
	}
	for _, p := range append(append([]string{}, may.read...), may.write...) {
		if p != "" && inside(filepath.Join(top, "home/secret"), p) {
			t.Error("let into", p)
		}
	}
	s.granted = []string{filepath.Join(s.modFolder("Mods/Good"), "UserSettings")}
	if may, err := s.allow([]string{"--mod", "Mods/Good"}); err != nil || len(may.granted) != 1 {
		t.Error(may.granted, err)
	}
	if may, err := s.allow([]string{"--menu"}); err != nil || len(may.granted) != 0 {
		t.Error("another mod's folder stays open:", may.granted, err)
	}
	os.RemoveAll(s.granted[0])
	os.Symlink(filepath.Join(top, "home"), s.granted[0])
	if _, err := s.allow([]string{"--mod", "Mods/Good"}); err == nil {
		t.Error("a link in the place of an allowed folder")
	}
}

func TestWants(t *testing.T) {
	s, top := set(t)
	s.game = filepath.Join(top, "bin", "oc4core")
	folder := filepath.Join(s.mod, "UserSettings")
	if answer, _ := s.request("folder\t"+folder+"\t0", nil, nil); answer != "later" {
		t.Error(answer)
	}
	for i := 0; i < 9; i++ {
		d := filepath.Join(s.mod, "More"+string(rune('a'+i)))
		os.Mkdir(d, 0o755)
		s.request("folder\t"+d+"\t0", nil, nil)
	}
	if n := len(wants(s.mod)); n != 3 {
		t.Error("wishes kept:", n)
	}
	// The next time: asked before the game, and only for this mod.
	for answer, n := range map[string]int{"yes": 3, "no": 0} {
		t.Setenv("OC4_START_ANSWER", answer)
		later := &starter{asked: map[string]bool{}, civ4: s.civ4, documents: s.documents, game: s.game}
		if may, err := later.allow([]string{"--menu"}); err != nil || len(may.granted) != 0 || later.questions != 0 {
			t.Error("without the mod:", may.granted, err)
		}
		if may, err := later.allow([]string{"--mod", "Mods/Good"}); err != nil || len(may.granted) != n || later.questions != 3 {
			t.Error(answer, may.granted, later.questions, err)
		}
	}
}

func TestMods(t *testing.T) {
	s, top := set(t)
	s.game = filepath.Join(top, "bin", "oc4core")
	if got := strings.Join(s.plainStart(), " "); got != "--menu" {
		t.Error(got)
	}
	s.rememberMod([]string{"--menu", "--mod", "Mods/Good"})
	s.rememberMod([]string{"--menu", "--mod", "Mods/Good"})
	if got := strings.Join(s.plainStart(), " "); got != "--menu --mod Mods/Good" || len(s.knownMods()) != 1 || s.knownMods()[0].folder != `Mods\Good\` {
		t.Error(got, s.knownMods())
	}
	s.rememberMod([]string{"--menu"})
	if got := strings.Join(s.plainStart(), " "); got != "--menu" || len(s.knownMods()) != 2 {
		t.Error(got, s.knownMods())
	}
}
