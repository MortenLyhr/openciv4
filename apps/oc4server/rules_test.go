package main

import (
	"bytes"
	"compress/gzip"
	"encoding/binary"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"testing"
)

func packed(files ...string) *bytes.Buffer { // path, text, path, text
	var b bytes.Buffer
	z := gzip.NewWriter(&b)
	for _, text := range files {
		binary.Write(z, binary.LittleEndian, uint32(len(text)))
		io.WriteString(z, text)
	}
	z.Close()
	return &b
}

func TestRules(t *testing.T) {
	good := []string{"Beyond the Sword/Assets/XML/a.xml", "<a/>", "PublicMaps/Terra.py", "x = 1", "Assets/Python/Entry Points/b.py", ""}
	for name, files := range map[string][]string{
		"up":        append(good, "Assets/../../b.py", ""),
		"up inside": append(good, "Assets/x/../b.py", ""),
		"absolute":  append(good, "/Assets/b.py", ""),
		"backslash": append(good, `Assets\..\..\b.py`, ""),
		"program":   append(good, "Assets/CvGameCoreDLL.dll", ""),
		"elsewhere": append(good, "Mods/x/b.py", ""),
		"twice":     append(good, "PublicMaps/Terra.py", ""),
		"no rules":  {"PublicMaps/Terra.py", ""},
		"nothing":   {},
	} {
		at := filepath.Join(t.TempDir(), "in", "civ4")
		if unpackRules(packed(files...), at) == nil {
			t.Errorf("%s: taken", name)
		}
		if out, _ := filepath.Glob(filepath.Join(at, "..", "*.py")); len(out) != 0 {
			t.Errorf("%s: %v", name, out)
		}
	}
	short := packed(good...)
	short.Truncate(short.Len() - 12)
	if unpackRules(short, filepath.Join(t.TempDir(), "x")) == nil {
		t.Error("cut short, and taken")
	}

	s, _, open := setUp(t)
	folder := filepath.Join(t.TempDir(), "civ4")
	tried := 0
	s.rules = &rules{folder: folder, load: func() ([]*mod, error) { tried++; return s.games.allMods(), nil }}
	send := func(b browser, body io.Reader) int {
		a, err := b.Post(b.at+"/api/rules", "application/octet-stream", body)
		if err != nil {
			t.Fatal(err)
		}
		a.Body.Close()
		return a.StatusCode
	}
	host, stranger := open(), open()
	if send(stranger, packed(good...)) != http.StatusForbidden {
		t.Error("a stranger sends rules")
	}
	host.setsUp(s)
	host.says("/api/me", `"rules":false`)
	if send(host, packed("Assets/../../b.py", "")) != http.StatusBadRequest || tried != 0 {
		t.Error("bad files are taken")
	}
	if send(host, packed(good...)) != http.StatusOK || tried != 1 {
		t.Error("the rules are not taken")
	}
	if text, err := os.ReadFile(filepath.Join(folder, "PublicMaps", "Terra.py")); err != nil || string(text) != "x = 1" {
		t.Error(string(text), err)
	}
	host.says("/api/me", `"rules":true`)
	if send(host, packed(good...)) != http.StatusConflict {
		t.Error("rules are changed under running games")
	}
	if a, _ := host.Get(host.at + "/civ4/PublicMaps/Terra.py"); a.StatusCode != http.StatusNotFound {
		t.Error("the rules are handed out")
	}
}
