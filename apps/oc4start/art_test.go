package main

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
)

// An art pack: installed from the list, only by https, used only with the files it was installed with, and never
// among the mods that can be loaded.
func TestArtPack(t *testing.T) {
	s, top := set(t)
	s.mod = ""
	serve := filepath.Join(top, "serve")
	os.Mkdir(serve, 0o755)
	open := httptest.NewServer(http.FileServer(http.Dir(serve)))
	defer open.Close()
	safe := httptest.NewTLSServer(http.FileServer(http.Dir(serve)))
	defer safe.Close()
	down := httptest.NewTLSServer(http.RedirectHandler(open.URL+"/art.zip", http.StatusFound))
	defer down.Close()
	was := web.Transport
	web.Transport = down.Client().Transport
	defer func() { web.Transport = was }()
	sum := makeZip(t, filepath.Join(serve, "art.zip"), "CustomAssets/Art/a.dds", "x")
	other := makeZip(t, filepath.Join(serve, "other.zip"), "Assets/a.py", "x")
	s.list = []listed{
		{section: "Art 1", id: "art", name: "Art", version: "1", url: safe.URL + "/art.zip", sha256: sum, target: "Art", art: true},
		{section: "Plain", id: "plain", name: "Plain", version: "1", url: open.URL + "/art.zip", sha256: sum, target: "Plain", art: true},
		{section: "Code", id: "code", name: "Code", version: "1", url: open.URL + "/other.zip", sha256: other, target: "Code"},
		{section: "Down", id: "down", name: "Down", version: "1", url: down.URL + "/art.zip", sha256: sum, target: "Down", art: true},
		{section: "Odd", id: "odd", name: "Odd", version: "1", url: safe.URL + "/other.zip", sha256: other, target: "Odd", art: true},
	}
	if s.artPack() != "" {
		t.Error("used before it is there")
	}
	for name, want := range map[string]string{"Code": "no ", "Down": "no ", "Plain": "no ", "Odd": "no ", "Art 1": "yes "} {
		if answer := s.install(name); !strings.HasPrefix(answer, want) {
			t.Error(name, answer)
		}
	}
	folder := filepath.Join(real(filepath.Join(s.own(), "Mods")), "Art")
	if s.artPack() != folder {
		t.Errorf("%q", s.artPack())
	}
	page := s.modsPage()
	if !strings.Contains(page, "i\x1fArt 1\x1fArt 1\x1f127.0.0.1\x1finstalled") || strings.Contains(page, `Mods\Art`) {
		t.Errorf("%q", page)
	}
	if s.isMod(folder) {
		t.Error("it can be loaded as a mod")
	}
	// (a game says what it was given; this program looks for its own again)
	if next, why := s.restart([]string{"--menu", "--art", "/etc"}); why != "" || slices.Contains(next, "--art") || slices.Contains(next, "/etc") {
		t.Error(next, why)
	}
	os.WriteFile(filepath.Join(folder, "CustomAssets", "Art", "b.dds"), []byte("x"), 0o644)
	if s.artPack() != "" {
		t.Error("used though its files changed")
	}
}

// An art pack of several downloads: one entry in the menu, all of them in one folder.
func TestArtPackOfParts(t *testing.T) {
	s, top := set(t)
	s.mod = ""
	serve := filepath.Join(top, "serve")
	os.Mkdir(serve, 0o755)
	site := httptest.NewTLSServer(http.FileServer(http.Dir(serve)))
	defer site.Close()
	was := web.Transport
	web.Transport = site.Client().Transport
	defer func() { web.Transport = was }()
	one := makeZip(t, filepath.Join(serve, "one.zip"), "CustomAssets/Art/a.dds", "x")
	two := makeZip(t, filepath.Join(serve, "two.zip"), "Resource/b.thm", "x")
	s.list = []listed{
		{section: "One", id: "one", name: "Art", version: "1", url: site.URL + "/one.zip", sha256: one, target: "Art", part: true},
		{section: "Two", id: "two", name: "Art", version: "1", url: site.URL + "/two.zip", sha256: two, target: "Art", part: true},
		{section: "Art 1", id: "art", name: "Art", version: "1", parts: []string{"one", "two"}, target: "Art", art: true},
	}
	if page := s.modsPage(); strings.Contains(page, "\x1fOne\x1f") || !strings.Contains(page, "i\x1fArt 1\x1fArt 1\x1f127.0.0.1\x1fready") {
		t.Errorf("%q", page)
	}
	if answer := s.install("One"); !strings.HasPrefix(answer, "no ") {
		t.Error("a part by itself:", answer)
	}
	if answer := s.install("Art 1"); !strings.HasPrefix(answer, "yes ") {
		t.Error(answer)
	}
	folder := s.artPack()
	for _, f := range []string{"CustomAssets/Art/a.dds", "Resource/b.thm"} {
		if _, err := os.Lstat(filepath.Join(folder, f)); folder == "" || err != nil {
			t.Error(f, "is not there")
		}
	}
	if page := s.modsPage(); !strings.Contains(page, "\x1finstalled") {
		t.Errorf("%q", page)
	}
}

func TestParseListed(t *testing.T) {
	line := func(url, kind string) string {
		return strings.Join([]string{"A", "a", "", "1", url, strings.Repeat("0", 64), "0", "A", "", "", "", "", kind}, "\t")
	}
	for text, want := range map[string]bool{
		line("https://x/a.zip", ""): true, line("http://x/a.zip", ""): false, line("https://x/a.zip", "art"): true,
		line("http://x/a.zip", "art"): false, line("file:///a.zip", "art"): false,
	} {
		if _, ok := parseListed(text); ok != want {
			t.Errorf("%q: %v", text, ok)
		}
	}
}
