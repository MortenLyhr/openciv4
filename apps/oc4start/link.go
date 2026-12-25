package main

import (
	"fmt"
	"io"
	"net"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"strconv"
	"strings"
	"sync"
	"time"

	"encoding/json"
)

// Friends on Tailscale: the helper (apps/oc4link) is the player's machine there. This program starts it,
// locked in too: it has the network, and its own folder with the sign-in. The door alone talks to it
// (Windows lets locked in programs reach each other only within one container), and the game asks here.

// (OC4_LINK: the helper, OC4_LINK_DIR: its folder, OC4_LINK_CONTROL: another control server,
// OC4_LINK_NAME: this machine's name there; the player's or a test's own surroundings,
// which the game neither sees nor changes)
func linkProgram() string {
	if p := os.Getenv("OC4_LINK"); p != "" {
		return real(p)
	}
	game, err := besideMe()
	if err != nil {
		return ""
	}
	beside := filepath.Join(filepath.Dir(game), strings.Replace(filepath.Base(game), "oc4core", "oc4link", 1))
	if _, err := os.Stat(beside); err != nil {
		if p := downloadedLink(); p != "" {
			return p
		}
	}
	return beside
}

// Where the sign-in is kept: a folder no cloud copies about, as it does Documents (who has the sign-in is the
// player to their friends' games), and on Windows not the one the installer empties.
func linkFolder() string {
	if d := os.Getenv("OC4_LINK_DIR"); d != "" {
		return real(d)
	}
	home, err := os.UserHomeDir()
	if err != nil {
		return ""
	}
	switch runtime.GOOS {
	case "windows":
		if d := os.Getenv("LOCALAPPDATA"); d != "" {
			return real(filepath.Join(d, "openciv4-tailscale"))
		}
		return ""
	case "darwin":
		return real(filepath.Join(home, "Library", "Application Support", "openciv4", "tailscale"))
	}
	if d := os.Getenv("XDG_STATE_HOME"); d != "" {
		return real(filepath.Join(d, "openciv4", "tailscale"))
	}
	return real(filepath.Join(home, ".local", "state", "openciv4", "tailscale"))
}

func hasLink() bool {
	info, err := os.Stat(linkProgram())
	return err == nil && info.Mode().IsRegular() && linkFolder() != ""
}

func tailName(address string) bool {
	name, _, _ := strings.Cut(strings.ToLower(address), ":")
	return strings.HasSuffix(name, ".ts.net")
}

// The address of another control server, for what may reach this computer (startDoor); "" Tailscale's own.
// (OC4_START_BOXED=1: a test's server is in the door's container itself)
func linkControl() string {
	u, err := url.Parse(os.Getenv("OC4_LINK_CONTROL"))
	if err != nil || u.Host == "" || os.Getenv("OC4_START_BOXED") == "1" {
		return ""
	}
	if u.Port() == "" {
		return net.JoinHostPort(u.Hostname(), "443")
	}
	return u.Host
}

func loopback(address string) bool {
	host, _, _ := net.SplitHostPort(address)
	ip := net.ParseIP(host)
	return host == "localhost" || ip != nil && ip.IsLoopback()
}

const tailQuestion = "OpenCiv4 wants to connect you with your friends through Tailscale.\n\nThey can join a game you host, and you can join theirs. Nothing else on this computer can be reached.\n\nAllow it until you close OpenCiv4?"

const tailAccount = "\n\nYou need a free Tailscale account. The first time, its sign-in page opens in your browser."

// (what the player should know before anything is downloaded)
func linkQuestion() string {
	text := tailQuestion
	if !hasLink() {
		text = strings.Replace(text, "\n\nAllow it", tailAccount+"\n\nOpenCiv4 first downloads a helper program for it (about 10 MB) from "+linkSite()+". It is used only if it is exactly the one this OpenCiv4 was made with.\n\nAllow it", 1)
	} else if _, err := os.Stat(linkFolder()); err != nil {
		text = strings.Replace(text, "\n\nAllow it", tailAccount+"\n\nAllow it", 1)
	}
	return text
}

func (s *starter) mayLink() bool { return mayHaveLink() && s.ask("tailscale", linkQuestion()) }

// (a no may have been a mistake: asked again at the next try, askAnew's three times at most)
func (s *starter) mayLinkNow() bool {
	if yes, asked := s.asked["tailscale"]; !asked || yes {
		return s.mayLink()
	}
	yes := mayHaveLink() && s.askAnew("tailscale", linkQuestion())
	s.asked["tailscale"] = yes
	return yes
}

// What a game may ask about Tailscale ("tailscale ..."), one line back:
//
//	tailscale                 can it be had                yes, no (nobody is asked)
//	tailscale status          how it stands; started       <state> <sign-in page> <this player's name> <error>, or no
//	                          (and downloaded: "download")
//	tailscale signin          the sign-in page opened      yes, no
//	tailscale host <port>     the game the door lets in    yes <what friends join>, or no <why>
//	                          there ("host <port> here")
//	tailscale unhost          no more                      yes
func (s *starter) tailscale(part []string, d *doorman) string {
	if len(part) == 0 {
		if mayHaveLink() {
			return "yes"
		}
		return "no"
	}
	if len(part) == 1 && part[0] == "status" {
		if !s.mayLinkNow() {
			return "no"
		}
		return s.linkStatus(d)
	}
	if !s.mayLink() {
		return "no"
	}
	switch {
	case part[0] == "signin" && len(part) == 1:
		if s.login == "" || time.Since(s.opened) < 3*time.Second {
			return "no"
		}
		s.opened = time.Now()
		openPage(s.login)
		return "yes"
	case part[0] == "host" && len(part) == 2 && d.here && d.port != "" && d.port == part[1]:
		return d.order("link", "host "+d.port, 25*time.Second)
	case part[0] == "unhost" && len(part) == 1:
		return d.order("link", "unhost", 10*time.Second)
	}
	return "no"
}

func (s *starter) linkStatus(d *doorman) string {
	ask := func() string { return d.order("link", "status", 10*time.Second) }
	answer := ask()
	if answer == "none" { // (none runs, or the file it left is of one that ended badly)
		if hasLink() {
			stillLink(linkProgram())
		}
		if state, why := s.getting.state(); state != "" {
			return state + "\t\t\t" + why
		}
		if err := startLink(); err != nil {
			say("Tailscale: %v", err)
			return "error\t\t\tthe Tailscale helper does not start"
		}
		for end := time.Now().Add(10 * time.Second); answer == "none" && time.Now().Before(end); {
			time.Sleep(200 * time.Millisecond)
			answer = ask()
		}
	}
	part := strings.Split(answer, "\t")
	if len(part) != 4 {
		return "error\t\t\tthe Tailscale helper does not answer"
	}
	s.login = ""
	if loginPage(part[1], os.Getenv("OC4_LINK_CONTROL")) {
		s.login = part[1]
	} else {
		part[1] = ""
	}
	return strings.Join(part, "\t")
}

var tailPage = regexp.MustCompile(`^https://login\.tailscale\.com/[0-9A-Za-z/_.?=&-]{1,200}$`)
var plainPage = regexp.MustCompile(`^https?://[0-9A-Za-z/_.?=&:\[\]-]{1,250}$`)

// Only Tailscale's own page is opened in the player's browser (or the given control server's).
func loginPage(page, control string) bool {
	return tailPage.MatchString(page) || control != "" && plainPage.MatchString(page) && strings.HasPrefix(page, strings.TrimSuffix(control, "/")+"/")
}

func startLink() error {
	folder := linkFolder()
	if err := os.MkdirAll(folder, 0o700); err != nil {
		return err
	}
	args := []string{"--dir", real(folder)}
	if c := os.Getenv("OC4_LINK_CONTROL"); c != "" {
		args = append(args, "--control", c)
	}
	if n := os.Getenv("OC4_LINK_NAME"); n != "" {
		args = append(args, "--name", n)
	}
	return startHelper(real(linkProgram()), real(folder), args, loopback(linkControl()))
}

// The door's own side: what it asks the helper. The helper's port and the word it wants to hear with each
// question are in a file in its folder, read again each time: another one may have been started since.
type helper struct {
	folder string
	mu     sync.Mutex
	port   int // the game open to friends (0 none)
	once   sync.Once
}

func (h *helper) ask(method, path string, wait time.Duration) (map[string]string, bool) {
	var at struct {
		Port   int    `json:"port"`
		Secret string `json:"secret"`
	}
	text, err := os.ReadFile(filepath.Join(h.folder, "oc4link.json"))
	if err != nil || json.Unmarshal(text, &at) != nil {
		return nil, false
	}
	c, err := net.DialTimeout("tcp", net.JoinHostPort("127.0.0.1", strconv.Itoa(at.Port)), 3*time.Second)
	if err != nil {
		return nil, false
	}
	defer c.Close()
	c.SetDeadline(time.Now().Add(wait))
	fmt.Fprintf(c, "%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nAccept: text/plain\r\nX-OC4-Secret: %s\r\nContent-Length: 0\r\n\r\n", method, path, at.Secret)
	all, _ := io.ReadAll(io.LimitReader(c, 64<<10))
	head, body, ok := strings.Cut(string(all), "\r\n\r\n")
	if _, code, _ := strings.Cut(head, " "); !ok || strings.HasPrefix(code, "403") {
		return nil, false
	}
	out := map[string]string{}
	for _, line := range strings.Split(body, "\n") {
		if key, value, ok := strings.Cut(line, " "); ok {
			out[key] = oneLine(value)
		}
	}
	h.once.Do(func() { go h.keep() })
	return out, true
}

func oneLine(text string) string {
	text = strings.Map(func(r rune) rune {
		if r < ' ' || r == 0x7f {
			return ' '
		}
		return r
	}, text)
	return text[:min(len(text), 300)]
}

// (asked now and then while a game is on, or the helper closes it to friends and ends)
func (h *helper) keep() {
	for range time.Tick(20 * time.Second) {
		h.mu.Lock()
		port := h.port
		h.mu.Unlock()
		if port != 0 {
			h.ask("POST", "/host?port="+strconv.Itoa(port), 15*time.Second)
		} else {
			h.ask("GET", "/status", 10*time.Second)
		}
	}
}

// The answer to the starter's "link ..." order.
func (h *helper) order(text string) string {
	what, value, _ := strings.Cut(text, " ")
	switch what {
	case "status":
		a, ok := h.ask("GET", "/status", 8*time.Second)
		if !ok {
			return "none"
		}
		return strings.Join([]string{a["state"], a["login"], a["name"], a["error"]}, "\t")
	case "host":
		port, _ := strconv.Atoi(value)
		a, _ := h.ask("POST", "/host?port="+strconv.Itoa(port), 20*time.Second)
		if a["address"] == "" {
			return "no\t" + a["error"]
		}
		h.mu.Lock()
		h.port = port
		h.mu.Unlock()
		return "yes\t" + a["address"]
	case "unhost":
		h.unhost()
		return "yes"
	}
	return "no"
}

func (h *helper) unhost() {
	h.mu.Lock()
	port := h.port
	h.port = 0
	h.mu.Unlock()
	if port != 0 {
		h.ask("POST", "/unhost?port="+strconv.Itoa(port), time.Second)
	}
}

// A friend's game: the helper reaches it, and is there for it at an address of this computer.
func (h *helper) reach(name string) (net.Conn, error) {
	a, _ := h.ask("POST", "/join?to="+url.QueryEscape(name), 30*time.Second)
	if a["address"] == "" {
		return nil, fmt.Errorf("%s: %s", name, a["error"])
	}
	return net.DialTimeout("tcp", a["address"], 4*time.Second)
}
