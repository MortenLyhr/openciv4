package main

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestMerge(t *testing.T) {
	for _, c := range []struct{ why, name, base, mine, next, want, clash string }{
		{"a value of the player's, a new one of the mod's", "a.ini", "[A]\nx = 1\ny = 1\n", "[A]\nx = 2\ny = 1\n", "; new\n[A]\nx = 1\ny = 3\nz = 9\n", "; new\n[A]\nx = 2\ny = 3\nz = 9\n", ""},
		{"both changed one", "a.INI", "[A]\nx = 1\n", "[a]\nX=2\n", "[A]\nx = 3\n", "[A]\nx = 2\n", "x = 2 (the new version: 3)"},
		{"one of the player's own, and a section", "a.ini", "[A]\nx=1\n[B]\ny=1\n", "[A]\nx=1\nmy=1\n[B]\ny=1\n[C]\nz=1\n", "[A]\nx=1\n\n[B]\ny=1\n", "[A]\nx=1\nmy=1\n\n[B]\ny=1\n\n[C]\nz=1\n", ""},
		{"one the mod took out", "a.ini", "[A]\nx=1\nold=1\n", "[A]\nx=1\nold=1\n", "[A]\nx=1\n", "[A]\nx=1\n", ""},
		{"not known before", "a.ini", "-", "[A]\nx=2\n", "[A]\nx=1\nnew=5\n", "[A]\nx=2\nnew=5\n", ""},
		{"without a section", "a.ini", "-", "x=2\nq=1\n", "x=1\n[A]\ny=1\n", "x=2\nq=1\n[A]\ny=1\n", ""},
		{"line ends", "a.ini", "-", "[A]\nx=2\n", "[A]\r\nx=1\r\ny=1\r\n", "[A]\r\nx=2\r\ny=1\r\n", ""},
		{"no ini", "a.ini", "-", "[A]\nwhat is this\n", "[A]\nx=1\n", "no", ""},
		{"a key twice", "a.ini", "-", "[A]\nx=1\nx=2\n", "[A]\nx=1\n", "no", ""},
		{"json", "a.json", `{"a":1,"in":{"x":1,"y":[1]}}`, `{"a":1,"in":{"x":2,"y":[1]},"my":"<&>"}`, "{\n  \"a\": 3,\n  \"in\": {\"x\": 1, \"y\": [2], \"new\": 1.50}\n}\n", "{\n  \"a\": 3,\n  \"in\": {\n    \"x\": 2,\n    \"y\": [\n      2\n    ],\n    \"new\": 1.50\n  },\n  \"my\": \"<&>\"\n}\n", ""},
		{"json, both", "a.json", `{"in":{"x":1}}`, `{"in":{"x":2}}`, `{"in":{"x":3}}`, "{\n\t\"in\": {\n\t\t\"x\": 2\n\t}\n}\n", "in.x = 2 (the new version: 3)"},
		{"json, broken", "a.json", "-", `{"a":`, `{"a":1}`, "no", ""},
		{"json, nothing to do", "a.json", `{"a":1}`, `{"a":1}`, `{"a":  2}`, `{"a":  2}`, ""},
		{"xml, two places", "a.xml", "<a>\n<b/>\n<c/>\n<d/>\n</a>\n", "<a>\n<my/>\n<b/>\n<c/>\n<d/>\n</a>\n", "<a>\n<b/>\n<c/>\n<e/>\n</a>\n", "<a>\n<my/>\n<b/>\n<c/>\n<e/>\n</a>\n", ""},
		{"xml, one place", "a.xml", "<a>\n<b/>\n</a>\n", "<a>\n<my/>\n</a>\n", "<a>\n<its/>\n</a>\n", "no", ""},
		{"xml that would not fit together", "a.xml", "<a>\n<b>\n1\n2\n</b>\n</a>\n", "<a>\n<z>\n1\n2\n</b>\n</a>\n", "<a>\n<b>\n1\n3\n</b>\n</a>\n", "no", ""},
		{"xml with lines put in, not known before", "init.xml", "-", "<a>\r\n<b/>\r\n<my/>\r\n</a>\r\n", "<a>\r\n<b/>\r\n</a>\r\n", "<a>\r\n<b/>\r\n<my/>\r\n</a>\r\n", ""},
		{"xml changed, not known before", "init.xml", "-", "<a>\n<my/>\n</a>\n", "<a>\n<b/>\n</a>\n", "no", ""},
		{"a script", "a.py", "a\nb\nc\n", "x\nb\nc\n", "a\nb\ny\n", "no", ""},
		{"no text", "a.ini", "-", "[A]\nx=\x00\n", "[A]\nx=1\n", "no", ""},
	} {
		base := []byte(c.base)
		if c.base == "-" {
			base = nil
		}
		out, clashes, ok := merge(c.name, base, []byte(c.mine), []byte(c.next))
		got := string(out)
		if !ok {
			got = "no"
		}
		if got != c.want || strings.Join(clashes, "|") != c.clash {
			t.Errorf("%s: %q %q, not %q %q", c.why, got, clashes, c.want, c.clash)
		}
	}
	// A long file with changes far apart.
	var b []string
	for i := range 20000 {
		b = append(b, strings.Repeat("x", i%7)+string(rune('a'+i%26)))
	}
	m, n := append([]string{"mine"}, b...), append(append([]string{}, b...), "its")
	n[10000] = "changed"
	want := strings.Join(append([]string{"mine"}, n...), "\n") + "\n"
	if out, _, ok := merge("a.xml", joinLines(b, "\n", true), joinLines(m, "\n", true), joinLines(n, "\n", true)); !ok || string(out) != want {
		t.Error("the long one", ok, len(out), len(want))
	}
}

func TestChanges(t *testing.T) {
	s, top := set(t)
	s.mod = ""
	serve := filepath.Join(top, "serve")
	os.Mkdir(serve, 0o755)
	site := httptest.NewTLSServer(http.FileServer(http.Dir(serve)))
	defer site.Close()
	was := web.Transport
	web.Transport = site.Client().Transport
	defer func() { web.Transport = was }()
	entry := listed{section: "M", id: "m", name: "M", target: "M", writes: "UserSettings"}
	release := func(version string, files ...string) {
		t.Helper()
		e := entry
		e.version, e.url = version, site.URL+"/"+version+".zip"
		e.sha256 = makeZip(t, filepath.Join(serve, version+".zip"), files...)
		s.list = []listed{e}
	}
	mod := filepath.Join(s.own(), "Mods", "M")
	read := func(rel string) string { b, _ := os.ReadFile(filepath.Join(mod, rel)); return string(b) }
	write := func(rel, text string) {
		os.MkdirAll(filepath.Dir(filepath.Join(mod, rel)), 0o755)
		os.WriteFile(filepath.Join(mod, rel), []byte(text), 0o644)
	}
	install := func() {
		t.Helper()
		s.again, s.questions = nil, 0
		t.Setenv("OC4_START_ANSWER", "yes")
		if a := s.install("M"); !strings.HasPrefix(a, "yes ") {
			t.Fatal(a)
		}
	}
	start := func(answer string, questions int) {
		t.Helper()
		s.again, s.questions = nil, 0
		t.Setenv("OC4_START_ANSWER", answer)
		if !s.admit(real(mod)) || s.questions != questions {
			t.Errorf("%d questions, not %d", s.questions, questions)
		}
		t.Setenv("OC4_START_ANSWER", "yes")
		if state, r := look(real(mod)); state != modUnchanged || r.Changes || len(r.Notes) != 0 {
			t.Error("not settled:", state, r)
		}
		if start := s.questions; !s.admit(real(mod)) || s.questions != start {
			t.Error("asked again")
		}
	}
	init1, init2 := "<c>\n<load a/>\n<!-- end -->\n</c>\n", "<c>\n<load z/>\n<load a/>\n<!-- end -->\n</c>\n"
	one := []string{"Assets/Config/init.txt", init1, "Assets/a.py", "a1", "Assets/b.py", "b1", "Assets/gone.py", "g", "Assets/gone2.py", "g", "Assets/core.dll", "c1", "UserSettings/o.ini", "[A]\nx = 1\ny = 1\n"}
	two := []string{"Assets/Config/init.txt", init2, "Assets/a.py", "a1", "Assets/b.py", "b2", "Assets/core.dll", "c2", "Assets/new.py", "n", "UserSettings/o.ini", "[A]\nx = 1\ny = 2\nz = 3\n"}
	mine := func() {
		write("Assets/Config/init.txt", strings.Replace(init1, "<!--", "<load my/>\n<!--", 1))
		write("Assets/a.py", "my a")
		write("Assets/b.py", "my b")
		write("Assets/gone2.py", "my g")
		write("Assets/core.dll", "my c")
		write("assets/My/my.py", "my")
		write("Assets/run.exe", "my")
		write("UserSettings/o.ini", "[A]\nx = 7\ny = 1\n")
	}
	// Nothing changed: nothing asked, and what the new version left out is gone.
	release("1", one...)
	install()
	start("yes", 0)
	release("2", two...)
	install()
	start("yes", 0)
	if read("Assets/gone.py") != "" || read("Assets/b.py") != "b2" || read("UserSettings/o.ini") != "[A]\nx = 1\ny = 2\nz = 3\n" {
		t.Error("a plain update:", read("UserSettings/o.ini"))
	}
	again := func(answer string, between func()) {
		t.Helper()
		os.RemoveAll(filepath.Join(s.own(), "Mods"))
		os.Remove(notesFile())
		os.RemoveAll(filepath.Join(filepath.Dir(notesFile()), "mods-original"))
		release("1", one...)
		install()
		mine()
		release("2", two...)
		install()
		if between != nil {
			between()
		}
		if read("UserSettings/o.ini") != "[A]\nx = 7\ny = 2\nz = 3\n" {
			t.Errorf("the settings: %q", read("UserSettings/o.ini"))
		}
		if read("Assets/a.py") != "a1" || read("Assets/My/my.py") != "" {
			t.Error("brought over without a yes")
		}
		start(answer, 1)
	}
	kept := func() {
		t.Helper()
		for rel, want := range map[string]string{
			"Assets/Config/init.txt": "<c>\n<load z/>\n<load a/>\n<load my/>\n<!-- end -->\n</c>\n",
			"Assets/a.py":            "my a", "Assets/b.py": "b2", "Assets/new.py": "n", "Assets/My/my.py": "my",
			"Assets/gone.py": "", "Assets/gone2.py": "", "Assets/core.dll": "c2", "Assets/run.exe": "",
		} {
			if got := read(rel); got != want {
				t.Errorf("%s: %q, not %q", rel, got, want)
			}
		}
	}
	again("yes", nil)
	kept()
	// And on to the next version: still the player's changes, measured by what version 2 came with.
	release("3", append(append([]string{}, two...), "Assets/third.py", "3")...)
	install()
	start("yes", 1)
	kept()
	if read("Assets/third.py") != "3" {
		t.Error("not the third")
	}
	again("no", nil)
	if read("Assets/a.py") != "a1" || read("Assets/My/my.py") != "" || read("Assets/Config/init.txt") != init2 {
		t.Error("brought over after a no")
	}
	// Installed once more before it was started: the changes are not lost.
	again("yes", install)
	kept()
	// Installed by an OpenCiv4 that kept no originals: the same release again, and a new one.
	old := func() {
		os.RemoveAll(filepath.Join(filepath.Dir(notesFile()), "mods-original"))
	}
	os.RemoveAll(filepath.Join(s.own(), "Mods"))
	os.Remove(notesFile())
	release("1", one...)
	install()
	mine()
	old()
	install()
	start("yes", 1)
	if read("Assets/a.py") != "my a" || read("Assets/b.py") != "my b" || read("Assets/gone2.py") != "my g" || read("Assets/core.dll") != "c1" || !strings.Contains(read("Assets/Config/init.txt"), "<load my/>") {
		t.Error("the same release again")
	}
	old()
	release("2b", append(append([]string{}, one[2:]...), "Assets/Config/init.txt", init1, "Assets/new.py", "n")...)
	install()
	start("yes", 1)
	if read("Assets/a.py") != "a1" || read("Assets/My/my.py") != "my" || !strings.Contains(read("Assets/Config/init.txt"), "<load my/>") {
		t.Error("nothing known of the one before")
	}
	// Known and unchanged, from before: its files are noted at the next start.
	old()
	release("2", two...)
	install()
	old()
	start("yes", 1)
	os.RemoveAll(filepath.Join(s.own(), "Mods"))
	os.Remove(notesFile())
	install()
	old()
	start("yes", 0)
	if readOriginals(originalsFile(real(mod), false)) == nil {
		t.Error("not noted")
	}
}
