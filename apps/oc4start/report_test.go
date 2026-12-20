package main

import (
	"archive/zip"
	"io"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestReport(t *testing.T) {
	s, top := set(t)
	home := filepath.Join(top, "home")
	t.Setenv("HOME", home)
	t.Setenv("USERPROFILE", home)
	write := func(path, text string) {
		os.MkdirAll(filepath.Dir(path), 0o755)
		if err := os.WriteFile(path, []byte(text), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	multi := filepath.Join(top, "docs/My Games/openciv4/Saves/multi")
	auto := filepath.Join(top, "docs/My Games/Beyond the Sword/Saves/multi/auto")
	write(filepath.Join(ownFolder("Logs"), "openciv4 1.txt"), "loading "+home+"/civ4 from 192.168.1.5:2056, civ4-bo.tail1.ts.net, fd7a:115c:a1e0::1 and 127.0.0.1 at 12:34:56")
	write(filepath.Join(multi, "out of sync 1.txt"), "player 1")
	write(filepath.Join(auto, "AutoSave_1.CivBeyondSwordSave"), "the save")
	// (what a harmful game would try)
	os.Symlink(filepath.Join(home, "secret"), filepath.Join(multi, "a.txt"))
	os.Symlink(filepath.Join(home, "secret"), filepath.Join(auto, "z.CivBeyondSwordSave"))

	path, err := s.writeReport()
	if err != nil {
		t.Fatal(err)
	}
	z, err := zip.OpenReader(path)
	if err != nil {
		t.Fatal(err)
	}
	defer z.Close()
	in := map[string]string{}
	for _, f := range z.File {
		r, _ := f.Open()
		b, _ := io.ReadAll(r)
		in[f.Name] = string(b)
	}
	if len(in) != 4 || in["what differed/out of sync 1.txt"] != "player 1" || in["last save/AutoSave_1.CivBeyondSwordSave"] != "the save" {
		t.Errorf("in the report: %v", in)
	}
	if got := in["logs/openciv4 1.txt"]; got != "loading ~/civ4 from <address>:2056, <address>, <address> and 127.0.0.1 at 12:34:56" {
		t.Errorf("the log: %q", got)
	}
	if !strings.Contains(in["READ ME FIRST.txt"], "built from source") || strings.Contains(in["READ ME FIRST.txt"], home) {
		t.Errorf("the text: %s", in["READ ME FIRST.txt"])
	}

	// the whole folder a link to elsewhere: nothing of it
	os.RemoveAll(multi)
	os.Symlink(home, multi)
	write(filepath.Join(home, "note.txt"), "private")
	z.Close() // (Windows does not delete what is being read)
	os.Remove(path)
	if path, err = s.writeReport(); err != nil {
		t.Fatal(err)
	}
	z2, err := zip.OpenReader(path)
	if err != nil {
		t.Fatal(err)
	}
	defer z2.Close()
	for _, f := range z2.File {
		if strings.HasPrefix(f.Name, "what differed") {
			t.Errorf("through a link: %s", f.Name)
		}
	}
}

func TestLogsKept(t *testing.T) {
	set(t)
	t.Setenv("OC4_START_LOG", "1")
	out, errs := os.Stdout, os.Stderr
	defer func() { os.Stdout, os.Stderr = out, errs }()
	for i := 0; i < 8; i++ {
		keepLog()
		say("start %d", i)
		os.Stdout.Close()
	}
	list, _ := os.ReadDir(ownFolder("Logs"))
	if len(list) != 5 {
		t.Errorf("%d logs kept", len(list))
	}
}

// Whoever started this program with its words going into a pipe or a file gets them there.
func TestLogElsewhere(t *testing.T) {
	set(t)
	out, errs := os.Stdout, os.Stderr
	defer func() { os.Stdout, os.Stderr = out, errs }()
	r, w, _ := os.Pipe()
	defer r.Close()
	defer w.Close()
	f, _ := os.Create(filepath.Join(t.TempDir(), "said.txt"))
	defer f.Close()
	for _, to := range []*os.File{w, f} {
		os.Stdout = to
		if keepLog(); os.Stdout != to {
			t.Errorf("%s: taken for nowhere", to.Name())
		}
	}
	none, _ := os.OpenFile(os.DevNull, os.O_WRONLY, 0)
	os.Stdout = none
	if keepLog(); os.Stdout == none {
		t.Error("the null device: nobody sees that")
	} else {
		os.Stdout.Close()
	}
	none.Close()
}

// A save named with other letters than its folder has ("Beyond the Sword" in "beyond the sword", as Wine makes it):
// the same file where the system says so, and only there.
func TestSaveSpelledAnotherWay(t *testing.T) {
	s, _ := set(t)
	saves := filepath.Join(s.original(), "Saves", "single")
	os.MkdirAll(saves, 0o755)
	save := filepath.Join(saves, "A.CivBeyondSwordSave")
	os.WriteFile(save, []byte("x"), 0o644)
	if !s.isSave(save) {
		t.Fatal("its own save")
	}
	other := filepath.Join(filepath.Dir(s.original()), strings.ToUpper(filepath.Base(s.original())), "Saves", "single", "A.CivBeyondSwordSave")
	_, err := os.Stat(other)
	if got := s.isSave(other); got != (err == nil) {
		t.Errorf("spelled another way: %v, the system finds it: %v", got, err == nil)
	}
	outside := filepath.Join(t.TempDir(), "B.CivBeyondSwordSave")
	os.WriteFile(outside, []byte("x"), 0o644)
	if s.isSave(outside) {
		t.Error("a file elsewhere")
	}
}
