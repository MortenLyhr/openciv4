package main

import (
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

// The game's program: oc4core.js, WebAssembly in Node, which reaches nothing but the folders named here and has no network; or
// oc4core itself, which is quicker and takes less memory, and is not locked in: for players one trusts.
type engine struct {
	program, node string
}

func (e engine) wasm() bool { return strings.HasSuffix(e.program, ".js") }

// The game run on the rules in civ4, with the mod m, in a folder of its own: the only one it may write in.
func (e engine) command(civ4 string, m *mod, folder string, args ...string) *exec.Cmd {
	folder = whole(folder)
	if !e.wasm() {
		first := []string{"--civ4", civ4}
		if m != nil && m.folder != "" {
			first = append(first, "--mod", m.folder)
		}
		c := exec.Command(e.program, append(first, args...)...)
		c.Env = append(os.Environ(), "OC4_DOCUMENTS="+filepath.Join(folder, "documents"), "OC4_UNLOCKED=1", "SDL_MAC_BACKGROUND_APP=1")
		return c
	}
	here := whole(filepath.Dir(e.program))
	program := "oc4core.js"
	mounts := [][2]string{{"/civ4", whole(civ4)}, {"/python", filepath.Join(here, "python")}}
	first := []string{"--civ4", "/civ4", "--python-home", "/python"}
	if m != nil && m.folder != "" {
		if m.Page != "" { // (packed with a game core of its own)
			program = "oc4core_mod.js"
		}
		at := "/mods/" + filepath.Base(m.folder)
		mounts = append(mounts, [2]string{at, whole(m.folder)})
		first = append(first, "--mod", at)
	}
	node := []string{"--permission", "--allow-worker", "--disable-warning=SecurityWarning", "--allow-fs-read=" + here, "--allow-fs-read=" + folder, "--allow-fs-write=" + folder}
	list := []string{}
	for _, m := range mounts {
		list = append(list, m[0]+"="+m[1])
		node = append(node, "--allow-fs-read="+m[1])
	}
	node = append(node, filepath.Join(here, program))
	c := exec.Command(e.node, append(append(node, first...), args...)...)
	c.Dir = folder // (/work, for the game)
	c.Env = []string{"PATH=" + os.Getenv("PATH"), "SYSTEMROOT=" + os.Getenv("SYSTEMROOT"), "OC4_MOUNTS=" + strings.Join(list, ";"), "OC4_DOCUMENTS=/work/documents"}
	if log := os.Getenv("OC4_MP_LOG"); log != "" { // (development)
		c.Env = append(c.Env, "OC4_MP_LOG=/work/frames")
	}
	return c
}

// Where the game sees a file of its folder.
func (e engine) in(folder, name string) string {
	if e.wasm() {
		return "/work/" + name
	}
	return filepath.Join(folder, name)
}

func whole(path string) string {
	if at, err := filepath.Abs(path); err == nil {
		path = at
	}
	if at, err := filepath.EvalSymlinks(path); err == nil {
		path = at
	}
	return path
}
