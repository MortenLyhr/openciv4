package main

import (
	"archive/zip"
	"bytes"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

// (the test program stands in for this one when it is started as the unpacker)
func TestMain(m *testing.M) {
	if len(os.Args) == 3 && os.Args[1] == "door" {
		os.Exit(door(os.Args[2]))
	}
	if len(os.Args) == 4 && os.Args[1] == "unpack" {
		if os.Args[3] == "breakout" {
			os.Exit(breakOut(os.Args[2]))
		}
		os.Exit(unpack(os.Args[2], os.Args[3]))
	}
	os.Exit(m.Run())
}

func makeZip(t *testing.T, path string, files ...string) string {
	var b bytes.Buffer
	z := zip.NewWriter(&b)
	for i := 0; i+1 < len(files); i += 2 {
		h := &zip.FileHeader{Name: files[i], Method: zip.Deflate}
		h.SetMode(0o644)
		if strings.HasPrefix(files[i+1], "LINK ") {
			h.SetMode(0o777 | os.ModeSymlink)
		}
		w, err := z.CreateHeader(h)
		if err != nil {
			t.Fatal(err)
		}
		w.Write([]byte(strings.TrimPrefix(files[i+1], "LINK ")))
	}
	z.Close()
	if err := os.WriteFile(path, b.Bytes(), 0o644); err != nil {
		t.Fatal(err)
	}
	sum, _ := fileSum(path)
	return sum
}

func TestNames(t *testing.T) {
	for name, ok := range map[string]bool{"BUG + BULL": true, "Mod 1.2": true, "": false, "..": false, ".x": false, "a/b": false, `a\b`: false, "c:": false, "NUL": false, "nul.txt": false, "COM1": false, "a.": false, "a ": false, "a\nb": false, "a\u202eb": false} {
		if folderName(name) != ok {
			t.Errorf("%q: %v", name, !ok)
		}
	}
	for name, want := range map[string]string{"a/b/c.txt": "b/c.txt", `a\b\c.txt`: "b/c.txt", "a/": "", "./a/b": "b"} {
		if got, err := placeOf(name, 1); err != nil || got != want {
			t.Errorf("%q: %q %v", name, got, err)
		}
	}
	for _, name := range []string{"/etc/x", "../x", "a/../../x", `..\x`, `c:\x`, "a/b:c", "a/b.", "a/b /c", "a/\x01"} {
		if got, err := placeOf(name, 0); err == nil {
			t.Errorf("%q passes as %q", name, got)
		}
	}
}

var testCore = map[string]string{"windows": "CvGameCoreDLL-x64.dll", "darwin": "libCvGameCoreDLL-arm64.dylib", "linux": "libCvGameCoreDLL-x64.so"}[runtime.GOOS]

func TestInstall(t *testing.T) {
	s, top := set(t)
	s.mod = ""
	serve := filepath.Join(top, "serve")
	os.Mkdir(serve, 0o755)
	site := httptest.NewTLSServer(http.FileServer(http.Dir(serve)))
	defer site.Close()
	was := web.Transport
	web.Transport = site.Client().Transport
	defer func() { web.Transport = was }()
	one := makeZip(t, filepath.Join(serve, "one.zip"), "Assets/Python/a.py", "one", "UserSettings/o.ini", "default", "UserSettings/new.ini", "default", "UserSettings/Sub/c.txt", "default", "Readme.txt", "one")
	two := makeZip(t, filepath.Join(serve, "two.zip"), "Two-1.0/Assets/b.xml", "two", "Two-1.0/Readme.txt", "two", "Two-1.0/Assets/"+testCore, "a core")
	s.list = []listed{
		{section: "One 1", id: "one", name: "One", version: "1", url: site.URL + "/one.zip", sha256: one, target: "One", writes: "UserSettings", ini: []string{"NoCustomAssets = 1"}},
		{section: "Two 1", id: "two", name: "Two", version: "1", url: site.URL + "/two.zip", sha256: two, strip: 1, target: "Two", core: "0123456789abcdef 1.2"},
		{section: "Both", id: "both", name: "Both", version: "1 + 1", target: "One + Two", writes: "UserSettings", parts: []string{"one", "two"}},
		{section: "Swapped", id: "swapped", name: "Swapped", version: "1", url: site.URL + "/two.zip", sha256: one, target: "Swapped"},
		{section: "Gone", id: "gone", name: "Gone", version: "1", url: site.URL + "/gone.zip", sha256: one, target: "Gone"},
		{section: "Open", id: "open", name: "Open", version: "1", url: strings.Replace(site.URL, "https", "http", 1) + "/one.zip", sha256: one, target: "Open"},
	}
	mods := filepath.Join(s.own(), "Mods")
	read := func(parts ...string) string {
		b, _ := os.ReadFile(filepath.Join(append([]string{mods}, parts...)...))
		return string(b)
	}
	got := func(request, want string) {
		t.Helper()
		if answer, _ := s.request(request, nil, nil); !strings.HasPrefix(answer, want) {
			t.Errorf("%q: %s", request, answer)
		}
	}
	got("install\tOne 1", "yes ")
	if read("One", "Assets", "Python", "a.py") != "one" || read("One", "One.ini") != "[CONFIG]\nNoCustomAssets = 1\n" {
		t.Error("not there")
	}
	state, r := look(real(filepath.Join(mods, "One")))
	if state != modUnchanged || !r.Listed || !r.May["UserSettings"] {
		t.Error(state, r)
	}
	got("install\tBoth", "yes ")
	if read("One + Two", "Readme.txt") != "two" || read("One + Two", "Assets", "b.xml") != "two" || read("One + Two", "UserSettings", "o.ini") != "default" {
		t.Error("the two are not together")
	}
	sum, _ := fileSum(filepath.Join(mods, "One + Two", "Assets", testCore))
	if got := read("One + Two", "Assets", "CvGameCoreDLL.mark"); got != "core = 0123456789abcdef\nversion = 1.2\nfile = "+sum+"\n" {
		t.Errorf("the core's mark: %q", got)
	}
	// Again, over one that was played with: its settings stay, its other files do not.
	os.WriteFile(filepath.Join(mods, "One", "UserSettings", "o.ini"), []byte("mine"), 0o644)
	os.WriteFile(filepath.Join(mods, "One", "Assets", "evil.py"), []byte("x"), 0o644)
	if page := s.modsPage(); !strings.Contains(page, "m\x1fMods\\One\\\x1fchanged\x1f1\x1f\x1f1\x1f127.0.0.1") || !strings.Contains(page, "i\x1fOne 1\x1fOne 1\x1f127.0.0.1\x1fready") || !strings.Contains(page, "i\x1fBoth\x1fBoth 1 + 1\x1f127.0.0.1, 127.0.0.1\x1finstalled") {
		t.Errorf("%q", page)
	}
	got("install\tOne 1", "yes ")
	if read("One", "UserSettings", "o.ini") != "mine" || read("One", "UserSettings", "new.ini") != "default" || read("One", "Assets", "evil.py") != "" || read(".replaced", "One", "Assets", "evil.py") != "x" {
		t.Error("not replaced as it should be")
	}
	// The same of one made of two, from its own folder and never from the other's; also where nothing is known of
	// the one there (put there by an OpenCiv4 from before this program).
	for _, known := range []bool{true, false} {
		s.again, s.questions = nil, 0
		os.WriteFile(filepath.Join(mods, "One + Two", "UserSettings", "o.ini"), []byte("both's"), 0o644)
		os.WriteFile(filepath.Join(mods, "One + Two", "UserSettings", "Sub", "c.txt"), []byte("columns"), 0o644)
		os.Remove(filepath.Join(mods, "One + Two", "UserSettings", "new.ini"))
		if !known {
			os.Remove(notesFile())
		}
		got("install\tBoth", "yes ")
		if read("One + Two", "UserSettings", "o.ini") != "both's" || read("One + Two", "UserSettings", "Sub", "c.txt") != "columns" || read("One + Two", "UserSettings", "new.ini") != "default" {
			t.Errorf("the settings of the two together are not kept (known: %v)", known)
		}
	}
	// Another zip of one part under the same version: the two together are there to be updated.
	s.list[1].sha256 = strings.Repeat("0", 64)
	if page := s.modsPage(); !strings.Contains(page, "i\x1fBoth\x1fBoth 1 + 1\x1f127.0.0.1, 127.0.0.1\x1fupdate") {
		t.Errorf("%q", page)
	}
	s.list[1].sha256 = two
	s.again = nil
	s.questions = 0
	for _, name := range []string{"Swapped", "Gone", "Open", "Nothing", "../x"} {
		got("install\t"+name, "no ")
	}
	s.mod = real(filepath.Join(mods, "One"))
	got("install\tOne 1", "no One is loaded now")
	s.mod = ""
	// Zips the player picks.
	pick := func(files ...string) string {
		p := filepath.Join(top, "Picked.zip")
		sum := makeZip(t, p, files...)
		t.Setenv("OC4_START_PICK", p)
		s.questions = 0
		return sum
	}
	pick("Assets/a.py", "x", "Readme.txt", "x")
	got("installzip", "yes Picked")
	pick("My Mod/Assets/a.py", "x", "__MACOSX/My Mod/._a", "x")
	got("installzip", "yes My Mod")
	if state, r := look(real(filepath.Join(mods, "My Mod"))); state != modUnchanged || r.Listed || len(r.May) != 0 {
		t.Error(state, r)
	}
	for why, files := range map[string][]string{
		"no mod":           {"a.txt", "x"},
		"two folders":      {"A/Assets/a", "x", "B/a", "x"},
		"climbs out":       {"Assets/a", "x", "Assets/../../../x", "x"},
		"a link":           {"Assets/a", "LINK /etc/passwd"},
		"a hidden folder":  {".x/Assets/a", "x"},
		"a file in a file": {"Assets/a", "x", "Assets/a/b", "x"},
	} {
		pick(files...)
		if answer := s.installZip(); !strings.HasPrefix(answer, "no ") {
			t.Error(why, answer)
		}
	}
	pick("My Mod/Assets/b.py", "x")
	t.Setenv("OC4_START_ANSWER", "no")
	got("installzip", "no Not installed")
	if read("My Mod", "Assets", "a.py") != "x" {
		t.Error("replaced after a no")
	}
	t.Setenv("OC4_START_PICK", filepath.Join(serve, "one.zip"))
	t.Setenv("OC4_START_ANSWER", "yes")
	got("installzip", "yes One 1") // (known by its checksum)
	list, _ := os.ReadDir(mods)
	for _, e := range list {
		if strings.HasPrefix(e.Name(), ".installing") {
			t.Error("left behind:", e.Name())
		}
	}
}
