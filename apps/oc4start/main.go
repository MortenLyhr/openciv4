// oc4start starts OpenCiv4 locked in: the game reads its own files, writes its saves and settings, draws
// and plays sound, and nothing else. It has no network and starts no program. What it needs beyond that it
// asks for here, over a link of its own, and the player is asked by this program, not by the game: a game
// taken over by a harmful save or another player cannot say yes for them.
//
// Other players are reached by a third program (this one again, as "door"), which has the network, is
// locked in too, and hands the game one open link (door.go). Friends on Tailscale are reached through a fourth,
// oc4link (link.go).
//
//	oc4start [--game <oc4core>] [--also-read <folder>] [--also-write <folder>] <the game's own options>
//
// Nothing a game says is trusted: requests.go has every check.
package main

import (
	"bufio"
	"errors"
	"fmt"
	"os"
	"os/signal"
	"path/filepath"
	"runtime"
	"strings"
	"syscall"
	"time"
)

// What the game may reach this time.
type allowed struct {
	program   string   // the game's program
	read      []string // folders and files
	write     []string
	neverIn   []string // not to be written, though inside a folder of `write`
	granted   []string // folders the player lets its mod write in
	core      string   // where a mod's own game core is, if it has one
	documents string
	release   string
}

type starter struct {
	game      string   // oc4core
	first     []string // the options this program was started with, for the game
	civ4      string
	python    string
	documents string
	tools     []string // --also-read, --also-write: given outside, for tests
	toolsW    []string
	asked     map[string]bool // what the player was asked already, and the answer
	questions int
	again     map[string]int // how often it was asked about a mod
	list      []listed       // the mods OpenCiv4 knows (mods.ini)
	mod       string         // the mod's folder of the game running ("" none)
	warned    string         // the mod with only a 32-bit core the player plays anyway, until another is started
	open      []string       // the folders that mod may write in, this run
	port      string         // the port the player lets others in by ("" none yet)
	release   string         // which release this is ("" a build from source)
	newer     newer
	getting   download
	login     string // Tailscale's sign-in page, as the helper says it
	opened    time.Time
}

func say(format string, a ...any) { fmt.Fprintf(os.Stderr, "oc4start: "+format+"\n", a...) }

func main() {
	if len(os.Args) == 3 && os.Args[1] == "door" {
		os.Exit(door(os.Args[2]))
	}
	if len(os.Args) == 4 && os.Args[1] == "unpack" {
		os.Exit(unpack(os.Args[2], os.Args[3]))
	}
	if len(os.Args) > 1 && strings.HasPrefix(os.Args[1], "--veloapp-") {
		os.Exit(installerAsks(os.Args[1:]))
	}
	keepLog()
	s := &starter{asked: map[string]bool{}}
	say("OpenCiv4 starts, %s", time.Now().Format("2006-01-02 15:04:05 -0700"))
	if err := s.options(os.Args[1:]); err != nil {
		say("%v", err)
		tell(notStarted(err))
		os.Exit(2)
	}
	code, err := s.run()
	if err != nil {
		say("%v", err)
		tell(notStarted(err))
	}
	os.Exit(code)
}

// What the player is told when no window comes: the menu's Report a Problem cannot be reached then.
func notStarted(err error) string {
	return "OpenCiv4 did not start.\n\n" + clean(err.Error()) + "\n\nPlease tell us, with this text. What it wrote down is in:\n" + clean(ownFolder("Logs"))
}

func (s *starter) options(args []string) error {
	var err error
	if s.game, err = besideMe(); err != nil {
		return err
	}
	for i := 0; i < len(args); i++ {
		value := func() string {
			if i+1 < len(args) {
				i++
				return real(args[i])
			}
			return ""
		}
		switch args[i] {
		case "--game":
			s.game = value()
		case "--also-read":
			s.tools = append(s.tools, value())
		case "--also-write":
			s.toolsW = append(s.toolsW, value())
		default:
			s.first = append(s.first, args[i])
		}
	}
	if s.game, err = filepath.Abs(s.game); err != nil {
		return err
	}
	if _, err := os.Stat(s.game); err != nil {
		return fmt.Errorf("the game is not there: %s", s.game)
	}
	// The game itself knows where Beyond the Sword, its Python and the player's documents are. (Asked
	// with nothing that came from anyone else, so not locked in.)
	where, err := s.where()
	if err != nil {
		return err
	}
	if where["civ4"] == "" {
		if where, err = s.findCiv4(where["hint"]); err != nil {
			return err
		}
	}
	s.civ4, s.python, s.documents = real(where["civ4"]), real(where["python"]), real(where["documents"])
	if s.civ4 == "" || s.documents == "" {
		return errors.New("the game did not say where its files are")
	}
	s.release = where["release"]
	say("%s", s.version())
	// Given to the game at each start: it cannot look for them itself.
	s.first = without(s.first, "--civ4", "--python-home", "--art")
	if len(s.first) == 0 {
		s.first = s.plainStart()
	}
	return nil
}

// Which OpenCiv4 this is and on what system: near the top of the log, so that a log sent to us says it.
func (s *starter) version() string {
	release := s.release
	if release == "" {
		release = "built from source"
	}
	return fmt.Sprintf("OpenCiv4 %s on %s %s, %s", release, runtime.GOOS, runtime.GOARCH, systemVersion())
}

// The game's program, in the folder of this one.
func besideMe() (string, error) {
	me, err := os.Executable()
	if err != nil {
		return "", err
	}
	if me, err = filepath.EvalSymlinks(me); err != nil {
		return "", err
	}
	name := "oc4core"
	if runtime.GOOS == "windows" {
		name += ".exe"
	}
	return filepath.Join(filepath.Dir(me), name), nil
}

// A path as the system has it (links followed), or as given when it is not there yet.
func real(path string) string {
	if path == "" {
		return ""
	}
	if a, err := filepath.Abs(path); err == nil {
		path = a
	}
	if r, err := filepath.EvalSymlinks(path); err == nil {
		return r
	}
	// (not there yet: its folder's real place)
	if r, err := filepath.EvalSymlinks(filepath.Dir(path)); err == nil {
		return filepath.Join(r, filepath.Base(path))
	}
	return path
}

// The options without some that take a value.
func without(args []string, names ...string) []string {
	var out []string
	for i := 0; i < len(args); i++ {
		drop := false
		for _, n := range names {
			drop = drop || args[i] == n
		}
		if drop {
			i++
			continue
		}
		out = append(out, args[i])
	}
	return out
}

func valueOf(args []string, name string) string {
	for i := 0; i+1 < len(args); i++ {
		if args[i] == name {
			return args[i+1]
		}
	}
	return ""
}

// The folders of the game's own documents.
func (s *starter) own() string { return filepath.Join(s.documents, "My Games", "openciv4") }
func (s *starter) original() string {
	// (Wine and Windows spell it differently: the one that is there)
	games := filepath.Join(s.documents, "My Games")
	if list, err := os.ReadDir(games); err == nil {
		for _, e := range list {
			if strings.EqualFold(e.Name(), "Beyond the Sword") {
				return filepath.Join(games, e.Name())
			}
		}
	}
	return filepath.Join(games, "Beyond the Sword")
}

// What the game may reach when it is started with these options.
func (s *starter) allow(args []string) (allowed, error) {
	a := allowed{program: s.game, documents: s.documents, release: s.release}
	own, original := s.own(), s.original()
	for _, d := range []string{filepath.Join(own, "Saves"), filepath.Join(own, "Mods"), filepath.Join(original, "Saves"), filepath.Join(original, "Replays")} {
		if err := os.MkdirAll(d, 0o755); err != nil {
			return a, err
		}
	}
	// (mods.txt names programs to start, and the Mods folders hold scripts: read, never written)
	known := s.modsFile()
	if f, err := os.OpenFile(known, os.O_CREATE|os.O_APPEND, 0o644); err == nil {
		f.Close()
	}
	a.read = append([]string{filepath.Dir(s.game), s.civ4, s.python, original}, s.tools...)
	a.read = append(a.read, gameLibraries(s.game)...)
	a.write = append([]string{own, filepath.Join(original, "Saves"), filepath.Join(original, "Replays")}, s.toolsW...)
	a.neverIn = []string{known, filepath.Join(own, "Mods")}
	s.mod = ""
	if mod := valueOf(args, "--mod"); mod != "" {
		s.mod = s.modFolder(mod)
		a.read = append(a.read, s.mod)
		a.core = filepath.Join(s.mod, "Assets")
	}
	for _, a := range args {
		if a == "--menu" {
			s.rememberMod(args)
		}
	}
	// (files named by who started this program, never by a game: the saves a game may name are in folders it
	// reads anyway, and it could put a link to another file there)
	for _, name := range []string{"--load", "--exec", "--exec-first", "--probe-save"} {
		if f := valueOf(s.first, name); f != "" {
			a.read = append(a.read, real(f))
		}
	}
	for _, name := range []string{"--screenshot", "--save", "--profile-out"} {
		if f := valueOf(s.first, name); f != "" {
			a.write = append(a.write, filepath.Dir(real(f)))
		}
	}
	if d := valueOf(s.first, "--log-dir"); d != "" {
		os.MkdirAll(d, 0o755)
		a.write = append(a.write, real(d))
	}
	// (a game must not have put a link to somewhere else in the place of a folder it is let into)
	for _, p := range a.write {
		if real(p) != p {
			return a, fmt.Errorf("a folder of the game is a link to another place: %s", p)
		}
	}
	s.open = nil
	if s.mod != "" {
		if state, r := look(s.mod); state != modUnchanged {
			return a, fmt.Errorf("the mod %s changed as it was started", modName(s.mod))
		} else {
			for _, f := range allowedFolders(r) {
				if path := filepath.Join(s.mod, filepath.FromSlash(f)); real(path) == path {
					if _, err := os.Stat(path); err == nil {
						s.open = append(s.open, path)
					}
				}
			}
		}
	}
	a.granted = s.open
	return a, nil
}

// A mod as --mod names it: "Mods\Name" in the Beyond the Sword folder, or any folder by its full path.
func (s *starter) modFolder(mod string) string {
	if runtime.GOOS != "windows" {
		mod = strings.ReplaceAll(mod, `\`, "/")
	}
	if !filepath.IsAbs(mod) {
		mod = filepath.Join(s.civ4, "Beyond the Sword", mod)
	}
	return real(mod)
}

func (s *starter) run() (int, error) {
	// (what the player typed or clicked to start this program is their yes already)
	if p := valueOf(s.first, "--host"); p != "" {
		s.port = p
	}
	if at := valueOf(s.first, "--join"); at != "" {
		s.asked["join "+at] = true
		if tailName(at) {
			s.asked["tailscale"] = true
		}
	}
	for _, a := range s.first {
		if a == "--tailscale" {
			s.asked["tailscale"] = true
		}
	}
	s.lookForNewer()
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	args := s.first
	for {
		if mod := valueOf(args, "--mod"); mod == "" {
			s.warned = ""
		} else if !s.admit(s.modFolder(mod)) {
			say("started without the mod %s", mod)
			args = s.withoutMod(args)
		}
		next, code, err := s.once(args, stop)
		if err == nil && crashed(code) {
			say("the game crashed (%d)", code)
			if next == nil {
				tell(crashText(s.mod))
			}
		}
		if err != nil || next == nil {
			return code, err
		}
		say("the game starts again: %s", strings.Join(next, " "))
		args = next
	}
}

func crashText(mod string) string {
	if only32BitCore(mod) {
		return "OpenCiv4 has crashed.\n\nThe likely reason is the mod " + modName(mod) + ": " + wrongCore + "\n\nStart OpenCiv4 again without this mod."
	}
	return "OpenCiv4 has crashed.\n\nA game you were playing can be continued from its last save: start OpenCiv4 again and choose Load Game.\n\nTo help us mend it, choose Multiplayer and Report a Problem there."
}

// The menu without a mod, in place of what the options asked for.
func (s *starter) withoutMod(args []string) []string {
	out := []string{"--menu"}
	for _, name := range []string{"--log-dir", "--view-size", "--ui-scale", "--view-seconds", "--screenshot", "--keys"} {
		if v := valueOf(args, name); v != "" {
			out = append(out, name, v)
		}
	}
	return out
}

// One run of the game. The options it is to be started with again, or nil.
func (s *starter) once(args []string, stop chan os.Signal) ([]string, int, error) {
	may, err := s.allow(args)
	if err != nil {
		return nil, 1, err
	}
	var pipes [8]*os.File // the game's and the door's ends of the players' link; the game's and ours of the questions'
	for i := 0; i < 8; i += 2 {
		if pipes[i], pipes[i+1], err = os.Pipe(); err != nil {
			return nil, 1, err
		}
	}
	defer func() {
		for _, p := range pipes {
			p.Close()
		}
	}()
	linkIn, doorOut, doorIn, linkOut := pipes[0], pipes[1], pipes[2], pipes[3]
	askIn, answerOut, questionIn, askOut := pipes[4], pipes[5], pipes[6], pipes[7]

	full := append([]string{"--civ4", s.civ4}, args...)
	if s.python != "" {
		full = append(full, "--python-home", s.python)
	}
	if art := s.artPack(); art != "" { // (looked for at each start, never taken from a game)
		full = append(full, "--art", art)
	}
	game, err := startGame(may, full, []*os.File{linkIn, linkOut, askIn, askOut})
	if err != nil {
		return nil, 1, err
	}
	for _, p := range []*os.File{linkIn, linkOut, askIn, askOut} {
		p.Close()
	}
	d := &doorman{in: doorIn, out: doorOut}
	defer d.end()

	var next []string
	ended := make(chan int, 1)
	go func() { ended <- game.wait() }()
	lines := make(chan string)
	go func() {
		defer close(lines)
		r := bufio.NewScanner(questionIn)
		r.Buffer(make([]byte, 4096), 16<<10) // (a longer one ends the questions)
		for r.Scan() {
			lines <- r.Text()
		}
		questionIn.Close() // (a game that says something else waits for nothing)
	}()
	for {
		select {
		case <-stop:
			game.kill()
			<-ended
			return nil, 1, nil
		case code := <-ended:
			// (a restart asked for with its last breath)
			for wait := time.After(300 * time.Millisecond); next == nil; {
				select {
				case line, ok := <-lines:
					if ok {
						_, next = s.request(line, args, d)
						continue
					}
				case <-wait:
				}
				break
			}
			return next, code, nil
		case line, ok := <-lines:
			if !ok {
				lines = nil
				continue
			}
			answer, again := s.request(line, args, d)
			if again != nil {
				next = again
			}
			if answer == "now" { // (it starts again at once: nothing of it is lost yet)
				game.kill()
				<-ended
				return next, 0, nil
			}
			fmt.Fprintln(answerOut, answer)
		}
	}
}
