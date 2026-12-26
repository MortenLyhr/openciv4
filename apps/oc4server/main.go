// oc4server: a multiplayer server for the browser version. It hands out the page, keeps a list of games to join (the lobby),
// and runs each game as a program of its own with no player (oc4core --serve). Players' browsers reach their game through one
// WebSocket, so a single address is all that has to be let in: this computer's, a tunnel's, a rented server's.
package main

import (
	"context"
	"crypto/sha256"
	"embed"
	"encoding/base64"
	"encoding/binary"
	"encoding/json"
	"flag"
	"fmt"
	"io/fs"
	"log"
	"mime"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/signal"
	"path"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"syscall"
	"time"

	"github.com/coder/websocket"
)

//go:embed page
var page embed.FS

type request struct {
	Password, Name, Civ, Leader string
	Seat                        int
}

type server struct {
	games              *games
	accounts           *accounts
	rules              *rules
	web, address       string
	steamAt, discordAt string
	cloudflare         bool
	backups            *backups

	often, tries, passwords, plays *limiter
	asking                         counter
}

func main() {
	listen := flag.String("listen", "127.0.0.1:8710", "where the server listens")
	data := flag.String("data", "", "the folder it keeps its games in")
	game := flag.String("game", "", "the game's program: oc4core.js (WebAssembly, locked in) or oc4core (for players one trusts)")
	node := flag.String("node", "node", "Node, which runs oc4core.js")
	civ4 := flag.String("civ4", "", "the folder of Civilization IV: Beyond the Sword (empty: its rules are sent with the browser, at the setup)")
	web := flag.String("web", "", "the folder of the browser version (openciv4.html)")
	modFolder := flag.String("mods", "", "a folder with mods: those packed for the browser version can be played")
	idle := flag.Duration("idle", 10*time.Minute, "a game nobody is in is saved and put away after so long")
	most := flag.Int("most", 8, "games that may run at once")
	address := flag.String("address", "", "the server's address as players have it, https://... (empty: this computer only)")
	newAdmin := flag.Bool("new-admin", false, "only print a new setup link: who signs in with it is an administrator (the server may be running)")
	cloudflare := flag.Bool("behind-cloudflare", false, "players come through Cloudflare alone (its tunnel): it is believed when it says where one comes from")
	healthy := flag.Bool("healthy", false, "only ask the server on this computer whether it is well")
	steamAt := flag.String("steam-at", "https://steamcommunity.com/openid/login", "(for tests)")
	discordAt := flag.String("discord-at", "https://discord.com", "(for tests)")
	flag.Parse()
	at := strings.TrimSuffix(*address, "/")
	if at == "" {
		_, port, _ := net.SplitHostPort(*listen)
		at = "http://localhost:" + port
	} else if u, err := url.Parse(at); err != nil || u.Scheme != "https" || u.Host == "" || u.Path != "" || u.RawQuery != "" {
		log.Fatal("--address is like https://games.example.com")
	}
	if *healthy {
		_, port, _ := net.SplitHostPort(*listen)
		a, err := (&http.Client{Timeout: 5 * time.Second}).Get("http://127.0.0.1:" + port + "/api/me")
		if err != nil || a.StatusCode != http.StatusOK {
			os.Exit(1)
		}
		return
	}
	if *newAdmin && *data != "" {
		key, err := (&accounts{data: *data}).setupKey()
		if err != nil {
			log.Fatal(err)
		}
		fmt.Printf("Sign in here to be an administrator (it works once):\n%s/#setup=%s\n", at, key)
		return
	}
	for _, needed := range []string{*data, *game, *web} {
		if needed == "" {
			log.Fatal("needed: --data, --game, --web")
		}
	}
	if err := os.MkdirAll(*data, 0o700); err != nil {
		log.Fatal(err)
	}
	kept, all, err := openData(*data)
	if err != nil {
		log.Fatal(err)
	}
	defer kept.close()
	players, err := openAccounts(*data, kept, all)
	if err != nil {
		log.Fatal(err)
	}
	rules := &rules{folder: *civ4}
	if rules.folder == "" {
		rules.folder = filepath.Join(*data, "civ4")
	}
	runs := engine{*game, *node}
	rules.load = func() ([]*mod, error) { return readMods(*data, runs, rules.folder, *modFolder, *web) }
	games := openGames(*data, runs, rules.folder, *idle, *most, kept, all.Games, players.limits)
	if rules.has = hasRules(rules.folder); rules.has {
		mods, err := rules.load()
		if err != nil {
			log.Fatal(err)
		}
		games.setMods(mods)
	} else if *civ4 != "" {
		log.Fatal("no Beyond the Sword in ", *civ4)
	}
	s := newServer(games, rules, players, *web, at)
	s.steamAt, s.discordAt, s.cloudflare = *steamAt, *discordAt, *cloudflare
	go s.backups.daily()
	listener, err := net.Listen("tcp", *listen)
	if err != nil {
		log.Fatal(err)
	}
	keeper := &doorkeeper{Listener: listener, all: 2000, where: map[string]int{}}
	if !*cloudflare {
		keeper.each = 200
	}
	h := &http.Server{Handler: s.handler(), ReadHeaderTimeout: 10 * time.Second, ReadTimeout: 30 * time.Second, WriteTimeout: 15 * time.Minute, IdleTimeout: 2 * time.Minute,
		MaxHeaderBytes: 32 << 10}
	stop, done := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer done()
	go func() {
		<-stop.Done()
		h.Close()
	}()
	fmt.Printf("The lobby: %s/\n", at)
	if key := players.currentKey(); key != "" {
		fmt.Printf("Finish the setup here (whoever signs in with this link runs the server; it works once):\n%s/#setup=%s\n", at, key)
	}
	if err := h.Serve(keeper); err != http.ErrServerClosed {
		log.Print(err)
	}
	games.starting.Lock() // (none is started any more)
	games.close()
}

func newServer(games *games, rules *rules, players *accounts, web, address string) *server {
	return &server{games: games, rules: rules, accounts: players, web: web, address: address, backups: &backups{data: games.data, accounts: players, games: games},
		often: newLimiter(300, 200*time.Millisecond), tries: newLimiter(20, 15*time.Second), passwords: newLimiter(10, 6*time.Second), plays: newLimiter(20, 3*time.Second)}
}

// (what is sent here may take a while: the game's rules, a copy of a server)
func patient(w http.ResponseWriter) {
	c := http.NewResponseController(w)
	c.SetReadDeadline(time.Now().Add(15 * time.Minute))
	c.SetWriteDeadline(time.Now().Add(20 * time.Minute))
}

type handler = func(w http.ResponseWriter, r *http.Request, u *account)

func (s *server) handler() http.Handler {
	mux := http.NewServeMux()
	lobby, _ := fs.Sub(page, "page")
	for _, name := range []string{"/{$}", "/lobby.js", "/setup.js", "/lobby.css", "/steam.png", "/admin.html", "/admin.js"} {
		mux.Handle("GET "+name, http.FileServerFS(lobby))
	}
	mux.Handle("GET /", smaller(s.web, http.FileServer(noLists{http.Dir(s.web)})))
	mux.HandleFunc("GET /signin/{service}", s.limited(s.tries, s.signIn))
	mux.HandleFunc("GET /signin/{service}/back", s.limited(s.tries, s.signedIn))
	mux.HandleFunc("POST /api/signout", func(w http.ResponseWriter, r *http.Request) {
		s.accounts.signOut(r)
		s.cookie(w, "oc4-session", "", -1)
		answer(w, true)
	})
	mux.HandleFunc("GET /api/me", func(w http.ResponseWriter, r *http.Request) {
		out := map[string]any{"ready": s.accounts.ready() && s.rules.there(), "rules": s.rules.there(), "setup": s.mayset(r), "discord": s.accounts.discordID() != ""}
		if u := s.accounts.of(r); u != nil {
			me := map[string]any{"name": u.Name, "admin": u.Admin, "steam": u.Steam != "", "discord": u.Discord != "", "creates": s.accounts.creates(u)}
			if u.Admin {
				me["asking"] = s.accounts.asking()
			}
			out["me"] = me
		}
		if s.mayset(r) {
			out["discordID"], out["back"] = s.accounts.discordID(), s.address+"/signin/discord/back"
		}
		answer(w, out)
	})
	mux.HandleFunc("POST /api/setup", s.limited(s.tries, func(w http.ResponseWriter, r *http.Request) {
		var in struct{ Key string }
		if !read(w, r, &in) {
			return
		}
		if !s.accounts.isSetup(in.Key) {
			fail(w, http.StatusForbidden, "This setup link has been used, or is not this server's.")
			return
		}
		s.cookie(w, "oc4-setup", in.Key, time.Hour)
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/discord", func(w http.ResponseWriter, r *http.Request) {
		var in struct{ ID string }
		if !s.mayset(r) {
			fail(w, http.StatusForbidden, "Only an administrator can do this.")
		} else if !read(w, r, &in) {
			return
		} else if err := s.accounts.setDiscord(in.ID); err != nil {
			fail(w, http.StatusBadRequest, err.Error())
		} else {
			answer(w, true)
		}
	})
	admin := func(do handler) http.HandlerFunc {
		return s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
			if !u.Admin {
				fail(w, http.StatusForbidden, "Only an administrator can do this.")
				return
			}
			do(w, r, u)
		})
	}
	mux.HandleFunc("GET /api/admin", admin(func(w http.ResponseWriter, r *http.Request, u *account) { answer(w, s.overview(u)) }))
	mux.HandleFunc("POST /api/admin/accounts/{id}", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
		var in standing
		if !read(w, r, &in) {
			return
		} else if id := r.PathValue("id"); id == u.ID {
			fail(w, http.StatusConflict, "Another administrator has to do this for you.")
		} else if err := s.accounts.set(id, in); err != nil {
			fail(w, http.StatusBadRequest, err.Error())
		} else {
			if in.Blocked {
				s.games.cut(id)
			}
			answer(w, true)
		}
	}))
	mux.HandleFunc("POST /api/admin/options", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
		var in options
		if !read(w, r, &in) {
			return
		} else if err := s.accounts.setOptions(in); err != nil {
			fail(w, http.StatusBadRequest, err.Error())
		} else {
			answer(w, true)
		}
	}))
	s.backupWays(mux, admin)
	mux.HandleFunc("POST /api/name", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		var in struct{ Name string }
		if !read(w, r, &in) {
			return
		} else if name := strings.Join(strings.Fields(in.Name), " "); name == "" || name != fitName(name) {
			fail(w, http.StatusBadRequest, "Your name: up to 20 letters, digits, spaces and - _ . '")
		} else {
			s.accounts.called(u.ID, name)
			answer(w, true)
		}
	}))
	mux.HandleFunc("POST /api/ask", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		if err := s.accounts.ask(u.ID); err != nil {
			fail(w, http.StatusConflict, err.Error())
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("GET /api/games", func(w http.ResponseWriter, r *http.Request) {
		answer(w, map[string]any{"games": s.games.list(s.accounts.of(r), r.URL.Query().Get("game"))})
	})
	mux.HandleFunc("GET /api/mods", func(w http.ResponseWriter, r *http.Request) { answer(w, s.games.allMods()) })
	mux.HandleFunc("POST /api/rules", s.takeRules)
	mux.HandleFunc("POST /api/games", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		var in settings
		if !read(w, r, &in) {
			return
		}
		if s.accounts.creates(u) != "yes" {
			fail(w, http.StatusForbidden, "An administrator has to let you make games first.")
			return
		}
		g, err := s.games.create(in, u)
		if err != nil {
			fail(w, http.StatusBadRequest, err.Error())
			return
		}
		answer(w, g.ID)
	}))
	// (who runs the game: its maker, an administrator)
	maker := func(do func(w http.ResponseWriter, g *game)) http.HandlerFunc {
		return s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
			if g := s.games.get(r.PathValue("id")); g == nil {
				fail(w, http.StatusNotFound, "This game is not here any more.")
			} else if !g.runs(u) {
				fail(w, http.StatusForbidden, "Only who made the game can do this.")
			} else {
				do(w, g)
			}
		})
	}
	mux.HandleFunc("POST /api/games/{id}/end", maker(func(w http.ResponseWriter, g *game) {
		s.games.remove(g)
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/games/{id}/start", maker(func(w http.ResponseWriter, g *game) {
		if err := s.games.begin(g, true); err != nil {
			fail(w, http.StatusConflict, "Somebody has to take a seat first.")
		} else {
			answer(w, true)
		}
	}))
	// (a player: who has been let in, with the password if the game has one)
	player := func(do func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request)) http.HandlerFunc {
		return s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
			var in request
			if !read(w, r, &in) {
				return
			}
			g := s.games.get(r.PathValue("id"))
			if g == nil {
				fail(w, http.StatusNotFound, "This game is not here any more.")
				return
			}
			if !s.games.entered(g, u) {
				if in.Password != "" && !s.passwords.take(u.ID) {
					fail(w, http.StatusTooManyRequests, "Too many wrong passwords. Try again in a minute.")
					return
				} else if !g.opens(in.Password) {
					fail(w, http.StatusForbidden, "The password is not right.")
					return
				}
				s.games.letIn(g, u)
			}
			do(w, r, u, g, in)
		})
	}
	mux.HandleFunc("POST /api/games/{id}/sit", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if err := s.games.sit(g, u.ID, in.Seat, in.Name, in.Civ, in.Leader); err != nil {
			fail(w, http.StatusConflict, err.Error())
			return
		}
		s.accounts.called(u.ID, strings.Join(strings.Fields(in.Name), " "))
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/games/{id}/stand", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if mine, _ := s.games.place(g, u.ID); in.Seat != mine && !g.runs(u) {
			fail(w, http.StatusForbidden, "This is not your seat.")
			return
		}
		s.games.stand(g, in.Seat)
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/games/{id}/enter", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if mine, _ := s.games.place(g, u.ID); mine < 0 {
			fail(w, http.StatusForbidden, "Take a seat first.")
		} else if err := s.games.begin(g, false); err != nil {
			fail(w, http.StatusConflict, err.Error())
		} else if err := s.games.wake(r.Context(), g); err != nil {
			fail(w, http.StatusServiceUnavailable, err.Error())
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("GET /play/{id}", s.signed(s.play))
	return headers(contentPolicy(s.web), s.fewAtOnce(http.NewCrossOriginProtection().Handler(s.limitedWays(mux))))
}

func (s *server) limitedWays(next http.Handler) http.Handler {
	api := s.limited(s.often, next.ServeHTTP)
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if strings.HasPrefix(r.URL.Path, "/api/") || strings.HasPrefix(r.URL.Path, "/play/") {
			api(w, r)
		} else {
			next.ServeHTTP(&steady{w}, r)
		}
	})
}

func (s *server) signed(do handler) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if u := s.accounts.of(r); u != nil {
			do(w, r, u)
			return
		}
		fail(w, http.StatusUnauthorized, "Sign in first.")
	}
}

// Who may change the server's settings: an administrator, and who has the setup link.
func (s *server) mayset(r *http.Request) bool {
	if u := s.accounts.of(r); u != nil && u.Admin {
		return true
	}
	c, err := r.Cookie("oc4-setup")
	return err == nil && s.accounts.isSetup(c.Value)
}

func (s *server) overview(me *account) map[string]any {
	made, seated := map[string]int{}, map[string]int{}
	running, total := 0, 0
	s.games.mu.Lock()
	for _, g := range s.games.all {
		total++
		made[g.Maker]++
		for _, p := range g.Seats {
			if p.Owner != "" {
				seated[p.Owner]++
			}
		}
		g.mu.Lock()
		if g.run != nil {
			running++
		}
		g.mu.Unlock()
	}
	s.games.mu.Unlock()
	disk, _ := sizeOf(s.games.data, 100000)
	all := []map[string]any{}
	s.accounts.mu.Lock()
	defer s.accounts.mu.Unlock()
	for _, u := range s.accounts.all {
		all = append(all, map[string]any{"id": u.ID, "name": u.Name, "steam": u.Steam, "discord": u.DiscordName, "admin": u.Admin, "blocked": u.Blocked,
			"creates": u.Creates, "mostMade": u.MostMade, "mostRunning": u.MostRunning, "since": u.Since, "seen": u.Seen, "made": made[u.ID], "seated": seated[u.ID], "me": u.ID == me.ID})
	}
	return map[string]any{"accounts": all, "games": total, "running": running, "most": s.games.most, "disk": disk, "options": s.accounts.options, "backups": s.backups.list()}
}

// Said to the game before the player's own words: which seat this is, and who has it (Net.cpp, kSeat).
func seated(number int, name string) []byte {
	b := binary.LittleEndian.AppendUint32(nil, uint32(1+4+4+len(name)))
	b = append(b, 21)
	b = binary.LittleEndian.AppendUint32(b, uint32(number))
	b = binary.LittleEndian.AppendUint32(b, uint32(len(name)))
	return append(b, name...)
}

// (one link a seat: the page opened once more takes over from the one before)
func (g *game) linked(number int, end context.CancelFunc) {
	g.mu.Lock()
	defer g.mu.Unlock()
	if before := g.links[number]; before != nil {
		before()
	}
	if g.links == nil {
		g.links = map[int]context.CancelFunc{}
	}
	g.links[number] = end
}

// A player's link: a browser's WebSocket on one side, the game's own port on the other.
func (s *server) play(w http.ResponseWriter, r *http.Request, u *account) {
	g := s.games.get(r.PathValue("id"))
	if g == nil || !s.games.entered(g, u) {
		fail(w, http.StatusForbidden, "Enter the game in the lobby first.")
		return
	}
	if !s.plays.take(u.ID) {
		fail(w, http.StatusTooManyRequests, "Too many links. Wait a minute.")
		return
	}
	number, who := s.games.place(g, u.ID)
	if number < 0 || s.games.begin(g, false) != nil {
		fail(w, http.StatusForbidden, "Take a seat in the lobby first.")
		return
	}
	if err := s.games.wake(r.Context(), g); err != nil {
		fail(w, http.StatusServiceUnavailable, err.Error())
		return
	}
	link, err := g.connect()
	if err != nil {
		fail(w, http.StatusServiceUnavailable, "The game does not answer.")
		return
	}
	defer link.Close()
	socket, err := websocket.Accept(w, r, nil) // (from this server's own pages only)
	if err != nil {
		return
	}
	defer socket.CloseNow()
	socket.SetReadLimit(4 << 20)
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	if _, err := link.Write(seated(number, who.Name)); err != nil {
		return
	}
	g.linked(number, cancel)
	if now, _ := s.games.place(g, u.ID); now != number || s.accounts.blocked(u.ID) { // (while the game was starting)
		return
	}
	go func() {
		for beat := time.NewTicker(30 * time.Second); ; { // (a browser that is gone without a word)
			select {
			case <-ctx.Done(): // (ended by the lobby, too)
				beat.Stop()
				link.Close()
				return
			case <-beat.C:
				late, done := context.WithTimeout(ctx, 30*time.Second)
				err := socket.Ping(late)
				done()
				if err != nil {
					cancel()
				}
			}
		}
	}()
	go func() {
		defer cancel()
		b := make([]byte, 64<<10)
		for {
			n, err := link.Read(b)
			if n > 0 {
				late, done := context.WithTimeout(ctx, 30*time.Second)
				werr := socket.Write(late, websocket.MessageBinary, b[:n])
				done()
				if werr != nil {
					return
				}
			}
			if err != nil {
				return
			}
		}
	}()
	for said := (cutter{}); ; {
		_, b, err := socket.Read(ctx)
		if err != nil {
			return
		}
		if !said.pass(b) {
			log.Printf("game %s: %s sent something that is not the game's: the link is ended", g.ID, who.Name)
			return
		}
		if _, err := link.Write(b); err != nil {
			return
		}
	}
}

var inline = regexp.MustCompile(`(?s)<script>(.*?)</script>`)

// Only this server's own scripts run in its pages, and they speak to it alone. (The script inside the game's page is known by its hash.)
func contentPolicy(web string) string {
	known := map[string]bool{}
	scripts := "script-src 'self' blob: 'wasm-unsafe-eval'" // (blob: the game's sound makes its own)
	for _, name := range []string{"openciv4.html", "mod/openciv4.html"} {
		b, _ := os.ReadFile(filepath.Join(web, filepath.FromSlash(name)))
		for _, script := range inline.FindAllSubmatch(b, -1) {
			sum := sha256.Sum256(script[1])
			if hash := base64.StdEncoding.EncodeToString(sum[:]); !known[hash] {
				known[hash] = true
				scripts += " 'sha256-" + hash + "'"
			}
		}
	}
	return "default-src 'self'; " + scripts + "; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; media-src 'self' data: blob:; connect-src 'self' data: blob:; " +
		"worker-src 'self' blob:; object-src 'none'; base-uri 'none'; form-action 'self'; frame-ancestors 'self'"
}

// What the program needs to run threads (SharedArrayBuffer), and that no other page puts this one in a frame.
func headers(policy string, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("Cross-Origin-Opener-Policy", "same-origin")
		h.Set("Cross-Origin-Embedder-Policy", "require-corp")
		h.Set("Content-Security-Policy", policy)
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("X-Frame-Options", "SAMEORIGIN")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("Cache-Control", "no-cache")
		next.ServeHTTP(w, r)
	})
}

// Files that are there packed as well (openciv4.wasm.br, tools/server/pack.mjs) go out like that: a quarter of the bytes.
func smaller(folder string, next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		name := path.Clean("/" + r.URL.Path)
		at := filepath.Join(folder, filepath.FromSlash(name)+".br")
		if about, err := os.Stat(at); err != nil || !about.Mode().IsRegular() {
			next.ServeHTTP(w, r)
			return
		}
		w.Header().Set("Vary", "Accept-Encoding")
		takes := slices.ContainsFunc(strings.Split(r.Header.Get("Accept-Encoding"), ","), func(way string) bool { return strings.TrimSpace(way) == "br" })
		f, err := os.Open(at)
		if !takes || err != nil {
			next.ServeHTTP(w, r)
			return
		}
		defer f.Close()
		about, err := f.Stat()
		if err != nil {
			next.ServeHTTP(w, r)
			return
		}
		what := mime.TypeByExtension(path.Ext(name))
		if what == "" {
			what = "application/octet-stream"
		}
		w.Header().Set("Content-Type", what)
		w.Header().Set("Content-Encoding", "br")
		http.ServeContent(w, r, "", about.ModTime(), f)
	})
}

type noLists struct{ http.FileSystem }

func (n noLists) Open(name string) (http.File, error) {
	f, err := n.FileSystem.Open(name)
	if err != nil {
		return nil, err
	}
	if about, err := f.Stat(); err != nil || about.IsDir() {
		f.Close()
		return nil, os.ErrNotExist
	}
	return f, nil
}

// (Lax: a player comes back from Steam or Discord with it, but no other page can do anything with it)
func (s *server) cookie(w http.ResponseWriter, name, value string, last time.Duration) {
	age := int(last / time.Second)
	if last < 0 {
		age = -1
	}
	http.SetCookie(w, &http.Cookie{Name: name, Value: value, Path: "/", HttpOnly: true, SameSite: http.SameSiteLaxMode,
		Secure: strings.HasPrefix(s.address, "https://"), MaxAge: age})
}

func read(w http.ResponseWriter, r *http.Request, into any) bool {
	if err := json.NewDecoder(http.MaxBytesReader(w, r.Body, 16<<10)).Decode(into); err != nil {
		fail(w, http.StatusBadRequest, "The request could not be read.")
		return false
	}
	return true
}

func answer(w http.ResponseWriter, what any) {
	w.Header().Set("Content-Type", "application/json")
	json.NewEncoder(w).Encode(what)
}

func fail(w http.ResponseWriter, code int, why string) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	json.NewEncoder(w).Encode(map[string]string{"error": why})
}
