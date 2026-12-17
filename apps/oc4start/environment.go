package main

import (
	"bytes"
	"os"
	"os/exec"
	"strings"
)

// What the game sees of this program's surroundings: the player's other programs may keep passwords and
// keys in theirs.
func environment(more ...string) []string {
	keep := map[string]bool{"HOME": true, "USER": true, "LOGNAME": true, "LANG": true, "TMPDIR": true, "PATH": true, "DISPLAY": true, "SDL_MAC_BACKGROUND_APP": true, "WAYLAND_DISPLAY": true,
		"XDG_RUNTIME_DIR": true, "XDG_SESSION_TYPE": true, "__CF_USER_TEXT_ENCODING": true,
		"SYSTEMROOT": true, "SYSTEMDRIVE": true, "WINDIR": true, "TEMP": true, "TMP": true, "USERPROFILE": true, "LOCALAPPDATA": true, "APPDATA": true,
		"PROGRAMFILES": true, "PROGRAMFILES(X86)": true, "PROGRAMW6432": true, "PROGRAMDATA": true, "COMMONPROGRAMFILES": true, "NUMBER_OF_PROCESSORS": true,
		"PROCESSOR_ARCHITECTURE": true, "PROCESSOR_IDENTIFIER": true, "COMSPEC": true, "PATHEXT": true}
	var out []string
	for _, e := range os.Environ() {
		name, _, _ := strings.Cut(e, "=")
		name = strings.ToUpper(name)
		if keep[name] || strings.HasPrefix(name, "LC_") || strings.HasPrefix(name, "OC4_") && !strings.HasPrefix(name, "OC4_START") && name != "OC4_DOCUMENTS" && name != "OC4_RELEASE" && !strings.HasPrefix(name, "OC4_LINK") {
			out = append(out, e)
		}
	}
	return append(out, more...)
}

// Where the game's files are, as the game itself finds them, and the mods on its list.
func (s *starter) where() (map[string]string, error) {
	args := []string{"--where"}
	for _, name := range []string{"--civ4", "--python-home"} {
		if v := valueOf(s.first, name); v != "" {
			args = append(args, name, v)
		}
	}
	cmd := exec.Command(s.game, args...)
	quiet(cmd)
	var said bytes.Buffer
	cmd.Stderr = &said
	out, err := cmd.Output()
	if err != nil {
		return nil, &whereError{strings.TrimSpace(said.String()), err}
	}
	where := map[string]string{}
	s.list = nil
	for _, line := range strings.Split(string(out), "\n") {
		if text, ok := strings.CutPrefix(strings.TrimRight(line, "\r"), "listed\t"); ok {
			if e, ok := parseListed(text); ok {
				s.list = append(s.list, e)
			} else {
				say("not a mod of the list: %q", text)
			}
			continue
		}
		if name, value, ok := strings.Cut(strings.TrimRight(line, "\r"), "\t"); ok {
			where[name] = value
		}
	}
	return where, nil
}

type whereError struct {
	said string
	err  error
}

func (e *whereError) Error() string {
	if e.said != "" {
		return e.said
	}
	return e.err.Error()
}
