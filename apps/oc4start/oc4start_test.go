package main

import (
	"os"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"sync/atomic"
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
	if !s.admit(s.mod) {
		t.Fatal("the mod is not let in")
	}
	s.questions = 0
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
		"--menu\t--menu-page\tscenarioata": true,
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
		"--play\t--host\t2056\t--away\t5\t50\t--no-heal\t--resynced\t9\t1":         true,
		"--play\t--host\t2056\t--away\t5\t50\t--turn-timer\t-1":                    true,
		"--play\t--host\t2056\t--away\t5\t50\t--turn-timer\t3":                     true,
		"--turn-timer\t-x":                                                         false,
		"--away\t5":                                                                false,
		"--menu-join\t192.168.1.5:2056,civ4-bo.tail1.ts.net:2101":                  true,
		"--menu-join\t192.168.1.5:2056,-oProxyCommand=x":                           false,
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
	s.admit(s.mod) // (with that link in it)
	s.questions = 0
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
	if answer, next := s.request("folder\t"+filepath.Join(s.mod, "UserSettings")+"\t1", []string{"--menu"}, nil); answer != "now" || len(next) != 1 {
		t.Error(answer, next)
	}
	s.game = filepath.Join(top, "bin", "oc4core")
	if may, err := s.allow([]string{"--mod", "Mods/Good"}); err != nil || len(may.granted) != 1 {
		t.Error(may.granted, err)
	}
	if answer, next := s.request("folder\t"+filepath.Join(s.mod, "UserSettings")+"\t1", []string{"--menu"}, nil); answer != "no" || next != nil {
		t.Error("started again for ever:", answer)
	}
	// (asked in a game that is played: open from the next program on, which the game starts for its next game)
	s.open = nil
	if answer, next := s.request("folder\t"+filepath.Join(s.mod, "UserSettings")+"\t0", []string{"--menu"}, nil); answer != "later" || next != nil {
		t.Error("a game being played:", answer, next)
	}
}

// The settings folder comes with the yes to the mod only where it is one, and not over a no.
func TestSettingsFolder(t *testing.T) {
	s, _ := set(t)
	folder := filepath.Join(s.mod, settingsFolder)
	may := func() map[string]bool { return records()[s.mod].May }
	if !may()[settingsFolder] {
		t.Error("not with the yes:", may())
	}
	if s.forbidFolder(modNameThere(s), settingsFolder) != "yes" || may()[settingsFolder] {
		t.Error("not taken back:", may())
	}
	os.WriteFile(filepath.Join(s.mod, "Assets", "Python", "new.py"), []byte("x"), 0o644)
	if s.asked = map[string]bool{}; !s.admit(s.mod) || may()[settingsFolder] {
		t.Error("a changed mod got back what was taken:", may())
	}
	os.WriteFile(notesFile(), []byte("{}"), 0o600)
	os.WriteFile(filepath.Join(folder, "run.py"), []byte("x"), 0o644)
	if s.asked = map[string]bool{}; !s.admit(s.mod) || len(may()) != 0 {
		t.Error("a folder with a script in it:", may())
	}
}

func modNameThere(s *starter) string {
	for _, m := range s.modsThere() {
		if m.path == s.mod {
			return clean(m.name)
		}
	}
	return ""
}

func TestQuestions(t *testing.T) {
	s, _ := set(t)
	t.Setenv("OC4_START_ANSWER", "no")
	for i := 0; i < 50; i++ {
		s.ask("join host"+string(rune('a'+i%26)), "x")
	}
	if s.questions != mostQuestions {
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
	// (the game hosts, or plays at another's)
	as := func(fromGame bool, role int32) *cutter {
		c := &cutter{fromGame: fromGame, role: new(atomic.Int32)}
		c.role.Store(role)
		return c
	}
	hello, invite := []byte{2, 0, 0, 0, 1, 0}, []byte{2, 0, 0, 0, 17, 0}
	for _, first := range []struct {
		b        []byte
		fromGame bool
		is       int32
	}{{hello, true, gamePlays}, {hello, false, gameHosts}, {invite, true, gameHosts}, {invite, false, gamePlays}} {
		c := as(first.fromGame, unknown)
		if !c.pass(first.b) || c.role.Load() != first.is {
			t.Error("the first message does not tell who hosts:", first)
		}
	}
	if as(false, unknown).pass(frame) {
		t.Error("a frame from one who has not said who they are")
	}
	whole := append(append([]byte{}, ping...), frame...)
	c := as(true, gameHosts)
	for _, b := range whole { // (however it is cut up on the way)
		if !c.pass([]byte{b}) {
			t.Fatal("a whole message refused")
		}
	}
	if !as(true, gameHosts).pass(whole) {
		t.Error("two at once refused")
	}
	for name, b := range map[string][]byte{"a player's frame": frame, "nothing in it": {0, 0, 0, 0, 1}, "too long": {1, 0, 2, 0, 3}, "a browser": []byte("GET / HTTP/1.1\r\n")} {
		if as(false, gameHosts).pass(b) {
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
	s.mod = s.modFolder("Mods/Good")
	settings := filepath.Join(s.mod, "UserSettings")
	s.request("folder\t"+settings+"\t1", nil, nil)
	if may, err := s.allow([]string{"--mod", "Mods/Good"}); err != nil || len(may.granted) != 1 {
		t.Error(may.granted, err)
	}
	if may, err := s.allow([]string{"--menu"}); err != nil || len(may.granted) != 0 {
		t.Error("another mod's folder stays open:", may.granted, err)
	}
	os.RemoveAll(settings)
	os.Symlink(filepath.Join(top, "home"), settings)
	if _, err := s.allow([]string{"--mod", "Mods/Good"}); err == nil {
		t.Error("a link in the place of an allowed folder")
	}
}

// What the player said is kept, and holds while the mod's files are the same.
func TestKept(t *testing.T) {
	s, top := set(t)
	folder := filepath.Join(s.mod, "UserSettings")
	later := func(answer string) *starter {
		t.Setenv("OC4_START_ANSWER", answer)
		return &starter{asked: map[string]bool{}, civ4: s.civ4, documents: s.documents, game: filepath.Join(top, "bin", "oc4core"), mod: s.mod}
	}
	opened := func(s *starter) int {
		may, err := s.allow([]string{"--mod", "Mods/Good"})
		if err != nil {
			return -1
		}
		return len(may.granted)
	}
	// (the yes to the mod is one to its settings folder too: BUG saves there from its first game on)
	if n := later("no"); !n.admit(s.mod) || n.questions != 0 || opened(n) != 1 {
		t.Error("the settings folder is not open in the first game", n.questions)
	}
	// (a mod known from before that, with no answer about the folder yet: asked as it saves)
	files, err := fingerprint(s.mod, nil, false)
	if err != nil {
		t.Fatal(err)
	}
	if err := keepRecord(s.mod, record{Name: "Good", Since: today(), Files: files}); err != nil {
		t.Fatal(err)
	}
	// (a no is kept as well, and taken back on the Mods page alone)
	if answer, _ := later("no").request("folder\t"+folder+"\t0", nil, nil); answer != "no" {
		t.Error(answer)
	}
	n := later("yes")
	if answer, _ := n.request("folder\t"+folder+"\t0", nil, nil); answer != "no" || n.questions != 0 || opened(n) != 0 {
		t.Error("asked again after a no:", answer, n.questions)
	}
	if a := n.allowFolder(`Mods\Good\`, "UserSettings"); a != "yes" || n.questions != 1 || opened(n) != 1 {
		t.Error("the page's yes:", a, n.questions)
	}
	for _, f := range []string{"Assets", "../Good", ""} {
		if n.allowFolder(`Mods\Good\`, f) != "no" || n.forbidFolder(`Mods\Good\`, f) != "no" {
			t.Error("the page may open", f)
		}
	}
	// Settings saved, and what file windows leave, change nothing.
	os.WriteFile(filepath.Join(folder, "b.ini"), []byte("new"), 0o644)
	os.WriteFile(filepath.Join(s.mod, ".DS_Store"), []byte("new"), 0o644)
	n = later("no")
	if !n.admit(s.mod) || n.questions != 0 || opened(n) != 1 {
		t.Error("asked again for the same files")
	}
	// Taking away asks nobody.
	if a := n.forbidFolder(`Mods\Good\`, "UserSettings"); a != "yes" || n.questions != 0 || opened(n) != 0 {
		t.Error("taken away:", a)
	}
	later("yes").allowFolder(`Mods\Good\`, "UserSettings")
	// Any change of its files, a script among its settings, a link in their place: asked again.
	script := filepath.Join(s.mod, "Assets", "Python", "a.py")
	for _, c := range []struct {
		name   string
		change func()
	}{
		{"a new file", func() { os.WriteFile(script, []byte("a"), 0o644) }},
		{"other words", func() { os.WriteFile(script, []byte("b"), 0o644) }},
		{"one fewer", func() { os.WriteFile(script+"x", nil, 0o644); later("yes").admit(s.mod); os.Remove(script + "x") }},
		{"a script", func() { os.WriteFile(filepath.Join(folder, "x.py"), nil, 0o644) }},
		{"a link", func() { os.RemoveAll(folder); os.Symlink(filepath.Join(top, "home"), folder) }},
	} {
		c.change()
		n := later("no")
		if n.admit(s.mod) || n.questions != 1 || opened(n) != -1 {
			t.Error("not noticed:", c.name)
		}
		if !later("yes").admit(s.mod) {
			t.Error("not let in after a yes:", c.name)
		}
	}
	if n := opened(later("yes")); n != 0 {
		t.Error("the link is open")
	}
	// No more than a few folders, and a question shown three times at most.
	for i := 0; i < 9; i++ {
		d := filepath.Join(s.mod, "More"+string(rune('a'+i)))
		os.Mkdir(d, 0o755)
		s.request("folder\t"+d+"\t0", nil, nil)
	}
	if n := len(records()[s.mod].May); n != mostFolders {
		t.Error("folders:", n)
	}
	os.WriteFile(script, []byte("c"), 0o644)
	n = later("no")
	for i := 0; i < 9; i++ {
		if answer, next := n.request("restart\t--mod\tMods/Good\t--menu", nil, nil); answer != "no" || next != nil {
			t.Error(answer, next)
		}
	}
	if n.questions != 3 {
		t.Error("shown", n.questions, "times")
	}
	os.WriteFile(notesFile(), []byte("{ broken"), 0o600)
	if state, _ := look(s.mod); state != modNew {
		t.Error("a broken file:", state)
	}
}

// Every kind of message the game knows goes through the door, in the direction its line in Net.cpp says.
func TestKinds(t *testing.T) {
	source, err := os.ReadFile("../oc4core/Net.cpp")
	if err != nil {
		t.Skip("no Net.cpp here")
	}
	kinds := regexp.MustCompile(`(?m)^\t\t\tk[A-Z]\w+ = (\d+), +// (.*)$`).FindAllStringSubmatch(string(source), -1)
	if len(kinds) != 20 {
		t.Errorf("%d kinds of message found in Net.cpp, not 20: is each in hostSays or playerSays?", len(kinds))
	}
	for _, k := range kinds {
		n, _ := strconv.Atoi(k[1])
		either := strings.HasPrefix(k[2], "either way")
		host := either || strings.HasPrefix(k[2], "the host to") || strings.HasPrefix(k[2], "who hosts now")
		if host != mayPass(true, byte(n), 1) || (either || !host) != mayPass(false, byte(n), 1) {
			t.Errorf("kind %d (%s)", n, k[2])
		}
	}
	if mayPass(true, 21, 1) || mayPass(false, 21, 1) || mayPass(true, 19, 1) || mayPass(false, 20, 1) || mayPass(false, 17, 1) || mayPass(false, 2, 1) || mayPass(true, 3, 1) {
		t.Error("too much goes through")
	}
}
