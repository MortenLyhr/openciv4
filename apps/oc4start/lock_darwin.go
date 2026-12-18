package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
)

// macOS: sandbox-exec with a list of what is allowed; everything else is refused. (Apple calls the
// program deprecated; it is what there is for a program that is not signed for the App Sandbox.)

const gameRules = `(version 1)
(deny default)
(import "system.sb")
(allow file-read-metadata)
; the screen, the graphics card, sound out, the keyboard and mouse of its own window
; (the names are from Apple's own profiles in /System/Library/Sandbox/Profiles)
(system-graphics)
(allow iokit-open-service)
(allow iokit-open-user-client
  (iokit-user-client-class "AGXDeviceUserClient" "IOSurfaceRootUserClient" "IOHIDParamUserClient" "RootDomainUserClient" "IOAudioEngineUserClient"))
(allow iokit-get-properties)
(allow user-preference-read)
(allow mach-lookup
  (global-name "com.apple.windowserver.active" "com.apple.windowmanager.server" "com.apple.window_proxies" "com.apple.CARenderServer"
    "com.apple.dock.server" "com.apple.dock.fullscreen" "com.apple.fonts" "com.apple.iohideventsystem"
    "com.apple.coreservices.launchservicesd" "com.apple.lsd.mapdb" "com.apple.PowerManagement.control"
    "com.apple.MTLCompilerService" "com.apple.tsm.uiserver"
    "com.apple.audio.audiohald" "com.apple.audio.coreaudiod" "com.apple.audio.AudioComponentRegistrar" "com.apple.audioanalyticsd")
  (xpc-service-name "com.apple.MTLCompilerService"))
(allow ipc-posix-shm-read* (ipc-posix-name-regex #"^AudioIO") (ipc-posix-name "apple.shm.notification_center"))
(allow file-read* (subpath "/System/Library") (subpath "/Library/Fonts") (subpath "/Library/Audio"))
(allow file-read* file-write* (regex #"^/private/var/folders/[^/]+/[^/]+/C/oc4core(/|$)"))
`

const doorRules = `(version 1)
(deny default)
(import "system.sb")
(system-network)
(allow network*)
(allow file-read* (literal (param "SELF")) (literal "/private/etc/hosts") (literal "/private/etc/resolv.conf") (literal "/private/etc/services") (literal (param "LINK")))
(allow process-exec (literal (param "SELF")))
`

// The Tailscale helper: the network and its own folder. (Started in "/": the system's check of a server's
// certificate fails in a folder it may not read, seen 2026-12-17.)
const linkRules = `(version 1)
(deny default)
(import "system.sb")
(system-network)
(allow network*)
(allow file-read-metadata)
(allow file-read* (literal (param "SELF")) (literal "/private/etc/hosts") (literal "/private/etc/resolv.conf") (literal "/private/etc/services"))
(allow process-exec (literal (param "SELF")))
(allow file-read* file-write* (subpath (param "FOLDER")))
`

const unpackRules = `(version 1)
(deny default)
(import "system.sb")
(allow file-read-metadata)
(allow file-read* (literal (param "SELF")))
(allow process-exec (literal (param "SELF")))
(allow file-read* file-write* (subpath (param "FOLDER")))
`

func startGame(may allowed, args []string, files []*os.File) (*child, error) {
	rules := gameRules
	line := []string{"/usr/bin/sandbox-exec"}
	n := 0
	rule := func(format, path string) {
		if path == "" {
			return
		}
		name := fmt.Sprintf("P%d", n)
		n++
		line = append(line, "-D", name+"="+path)
		rules += strings.ReplaceAll(format, "@", `(param "`+name+`")`) + "\n"
	}
	for _, p := range may.read {
		rule("(allow file-read* (subpath @))", p)
	}
	rule("(allow file-map-executable (subpath @))", filepath.Dir(may.program))
	for _, p := range append(gameLibraries(may.program), may.read[2]) {
		rule("(allow file-map-executable (subpath @))", p)
	}
	rule("(allow file-map-executable (subpath @))", may.core) // (a mod's own game core)
	rule("(allow process-exec (literal @))", may.program)
	for _, p := range may.write {
		rule("(allow file-read* file-write* (subpath @))", p)
	}
	for _, p := range may.neverIn {
		rule("(deny file-write* (subpath @))", p)
	}
	// (nor moved out from under those rules, with the folder they are in)
	rule("(deny file-write-unlink (literal @))", may.write[0])
	for _, p := range may.granted {
		rule("(allow file-read* file-write* (subpath @))", p)
	}
	line = append(line, "-p", rules, may.program)
	env := environment("OC4_DOOR=3,4", "OC4_STARTER=5,6", "OC4_DOCUMENTS="+may.documents, "OC4_RELEASE="+may.release)
	return launch(env, files, filepath.Dir(may.program), append(line, args...)...)
}

// What the program loads from outside its own folder.
func gameLibraries(program string) []string {
	var out []string
	folder := filepath.Dir(program)
	if strings.HasSuffix(folder, ".app/Contents/MacOS") {
		return []string{filepath.Dir(folder)}
	}
	for _, p := range []string{filepath.Join(filepath.Dir(folder), "gamecore"), "/opt/homebrew/opt/gettext", "/opt/homebrew/Cellar/gettext"} { // (a build's own; the last two are what pyenv's Python leans on)
		if _, err := os.Stat(p); err == nil {
			out = append(out, p)
		}
	}
	return out
}

func startDoor(address string, files []*os.File) (*child, error) {
	me, err := os.Executable()
	if err != nil {
		return nil, err
	}
	me = real(me)
	return launch(environment(), files, "/", "/usr/bin/sandbox-exec", "-D", "SELF="+me, "-D", "LINK="+filepath.Join(linkFolder(), "oc4link.json"), "-p", doorRules, me, "door", linkFolder())
}

func startHelper(program, folder string, args []string, here bool) error {
	return launchApart(append([]string{"/usr/bin/sandbox-exec", "-D", "SELF=" + program, "-D", "FOLDER=" + folder, "-p", linkRules, program}, args...)...)
}

func openPage(page string) { show("/usr/bin/open", page) }

func openFolder(folder string) { show("/usr/bin/open", folder) }

func systemVersion() string {
	out, _ := exec.Command("/usr/bin/sw_vers", "-productVersion").Output()
	return "macOS " + strings.TrimSpace(string(out))
}

// Opens a zip (unpack.go): it may write in this folder and nothing else.
func startUnpack(folder, strip string, files []*os.File) (*child, error) {
	me, err := os.Executable()
	if err != nil {
		return nil, err
	}
	me, folder = real(me), real(folder)
	return launch(environment(), files, "/", "/usr/bin/sandbox-exec", "-D", "SELF="+me, "-D", "FOLDER="+folder, "-p", unpackRules, me, "unpack", folder, strip)
}
