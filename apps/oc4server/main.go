// oc4server: a multiplayer server for the browser version. It hands out the page, keeps a list of games to join (the lobby),
// and links the players of a game to the one of them who hosts it. It neither has the game nor plays it: it keeps the save and
// everybody's checksum of each turn. Players reach it through one WebSocket each, so a single address is all that has to be let
// in: this computer's, a tunnel's, a rented server's.
package main

import (
	"bytes"
	"context"
	"crypto/sha256"
	"embed"
	"encoding/json"
	"flag"
	"fmt"
	"io/fs"
	"log"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/signal"
	"regexp"
	"slices"
	"strings"
	"syscall"
	"time"
)

//go:embed page
var page embed.FS

type request struct {
	Password, Name, Civ, Leader string
	Seat                        int
}

// What this program is: a release's number and commit, put in when it is built (-ldflags "-X main.version=0.9.2-abc1234").
var version = "dev"

type server struct {
	games              *games
	accounts           *accounts
	address            string
	steamAt, discordAt string
	cloudflare         bool
	backups            *backups
	pages              []string
	codes              codes

	often, tries, passwords, plays, saves *limiter
	asking, saving                        counter // (requests open at once; saved games on their way here)
}

func main() {
	listen := flag.String("listen", "127.0.0.1:8710", "where the server listens")
	data := flag.String("data", "", "the folder it keeps its games in")
	most := flag.Int("most", 50, "games that may be played at once")
	stun := flag.String("stun", "stun:stun.cloudflare.com:3478", "a STUN server, which tells players' browsers how they can reach each other directly (empty: only in one network)")
	pages := flag.String("pages", "https://openciv4.org", "the page with the game that players come from, https://... (several: with a space between; links to games lead to the first)")
	address := flag.String("address", "", "the server's address as players have it, https://... (empty: this computer only)")
	newAdmin := flag.Bool("new-admin", false, "only print a new setup link: who signs in with it is an administrator (the server may be running)")
	cloudflare := flag.Bool("behind-cloudflare", false, "players come through Cloudflare alone (its tunnel): it is believed when it says where one comes from")
	healthy := flag.Bool("healthy", false, "only ask the server on this computer whether it is well")
	which := flag.Bool("version", false, "only print which version this is")
	keep := flag.Bool("keep-data", false, "only copy the list of accounts and games aside, before an update (no server may be running)")
	putBack := flag.Bool("put-data-back", false, "only put that copy back, after an update that was no good (no server may be running)")
	steamAt := flag.String("steam-at", "https://steamcommunity.com/openid/login", "(for tests)")
	discordAt := flag.String("discord-at", "https://discord.com", "(for tests)")
	disk := flag.Int("disk", 20, "gigabytes its data may take: no saves are kept beyond that")
	flag.Parse()
	if *which {
		fmt.Println(version)
		return
	}
	at := strings.TrimSuffix(*address, "/")
	if at == "" {
		_, port, _ := net.SplitHostPort(*listen)
		at = "http://localhost:" + port
	} else if u, err := url.Parse(at); err != nil || u.Scheme != "https" || u.Host == "" || u.Path != "" || u.RawQuery != "" {
		log.Fatal("--address is like https://games.example.com")
	}
	if *healthy {
		_, port, _ := net.SplitHostPort(*listen)
		a, err := (&http.Client{Timeout: 5 * time.Second}).Get("http://127.0.0.1:" + port + "/api/v1/me")
		if err != nil || a.StatusCode != http.StatusOK {
			os.Exit(1)
		}
		return
	}
	if (*keep || *putBack) && *data != "" {
		if err := keepData(*data, *putBack); err != nil {
			log.Fatal(err)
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
	if *data == "" {
		log.Fatal("needed: --data")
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
	games := openGames(*data, *most, kept, all.Games, players.limits)
	games.resume()
	games.diskMost = int64(*disk) << 30
	games.stun = strings.ReplaceAll(*stun, " ", "")
	s := newServer(games, players, at)
	if from, fits := pagesOf(*pages); fits {
		s.pages = from
	} else {
		log.Fatal("--pages is like https://games.example.com")
	}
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
	ended := make(chan struct{})
	go func() {
		defer close(ended)
		<-stop.Done()
		s.leave(h)
	}()
	fmt.Printf("This server: %s/\n", at)
	if key := players.currentKey(); key != "" {
		fmt.Printf("Finish the setup here (whoever signs in with this link runs the server; it works once):\n%s/#setup=%s\n", at, key)
	}
	fmt.Printf("Version %s\n", version)
	if err := h.Serve(keeper); err != http.ErrServerClosed {
		log.Print(err)
		done() // (it could not listen: nothing to wait for)
	}
	<-ended
}

// The server stops, to be started again in a moment (an update, as a rule): the pages in a game are told, so that they can say
// it to their players; a save on its way is taken to its end; who hosts which game is written down for the server that comes
// (handover.go). The pages link again by themselves.
func (s *server) leave(h *http.Server) {
	s.games.leaving.Store(true) // (no new links)
	s.games.say("update")
	for until := time.Now().Add(3 * time.Second); s.games.savesComing() && time.Now().Before(until); {
		time.Sleep(50 * time.Millisecond)
	}
	s.games.handOver()
	late, done := context.WithTimeout(context.Background(), 3*time.Second)
	defer done()
	if h.Shutdown(late) != nil { // (what is being answered is answered first)
		h.Close()
	}
	s.games.starting.Lock() // (none is started any more)
	s.games.close()
	time.Sleep(400 * time.Millisecond) // (the last words arrive)
}

func newServer(games *games, players *accounts, address string) *server {
	if strings.HasPrefix(address, "https://") {
		players.cookies = "__Host-" // (so that no other name under the same domain can set one)
	}
	return &server{games: games, accounts: players, address: address, backups: &backups{data: games.data, accounts: players, games: games},
		// (by address, and a university or a mobile network may have one for many: a page in the lobby asks 0.4 times a second)
		often: newLimiter(1200, 25*time.Millisecond), tries: newLimiter(60, 2*time.Second), passwords: newLimiter(10, 6*time.Second), plays: newLimiter(20, 3*time.Second), saves: newLimiter(30, 5*time.Second)}
}

// (what is sent here may take a while: a copy of a server)
func patient(w http.ResponseWriter) {
	c := http.NewResponseController(w)
	c.SetReadDeadline(time.Now().Add(15 * time.Minute))
	c.SetWriteDeadline(time.Now().Add(20 * time.Minute))
}

type handler = func(w http.ResponseWriter, r *http.Request, u *account)

func (s *server) handler() http.Handler {
	mux := http.NewServeMux()
	own, _ := fs.Sub(page, "page")
	for _, name := range []string{"/server.js", "/lobby.css", "/steam.png"} {
		mux.Handle("GET "+name, http.FileServerFS(own))
	}
	text := versioned(own, "index.html")
	mux.HandleFunc("GET /{$}", func(w http.ResponseWriter, r *http.Request) {
		if id := r.URL.Query().Get("game"); gameID.MatchString(id) && len(s.pages) > 0 { // (a link to a game: it is played on the page)
			http.Redirect(w, r, s.pages[0]+"/?"+url.Values{"server": {s.address}, "game": {id}}.Encode(), http.StatusSeeOther)
			return
		}
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Write(text)
	})
	for _, name := range []string{"/multiplayer.html", "/openciv4.html", "/mod/openciv4.html"} { // (where the game was, until a page of its own had it)
		mux.HandleFunc("GET "+name, func(w http.ResponseWriter, r *http.Request) {
			if len(s.pages) == 0 {
				http.NotFound(w, r)
				return
			}
			http.Redirect(w, r, s.pages[0]+"/", http.StatusSeeOther)
		})
	}
	mux.HandleFunc("GET /api/v1/signin/{service}", s.limited(s.tries, s.signIn))
	mux.HandleFunc("GET /signin/{service}/back", s.limited(s.tries, s.signedIn))
	mux.HandleFunc("POST /api/v1/signout", func(w http.ResponseWriter, r *http.Request) {
		s.accounts.signOut(r)
		s.cookie(w, "oc4-session", "", -1)
		answer(w, true)
	})
	// Pages and programs name the version they speak: another one, beside it, can be made without breaking them.
	mux.HandleFunc("GET /api", func(w http.ResponseWriter, r *http.Request) {
		answer(w, map[string]any{"versions": []int{1}, "server": version})
	})
	mux.HandleFunc("GET /api/v1/me", func(w http.ResponseWriter, r *http.Request) {
		out := map[string]any{"ready": s.accounts.ready(), "setup": s.mayset(r), "discord": s.accounts.discordID() != ""}
		if len(s.pages) > 0 {
			out["page"] = s.pages[0]
		}
		if u := s.accounts.of(r); u != nil {
			me := map[string]any{"name": u.Name, "admin": u.Admin, "steam": u.Steam != "", "discord": u.Discord != "", "creates": s.accounts.creates(u), "runs": u.Runs, "secret": true, "watch": true} // (secret: hidden games can be made here)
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
	mux.HandleFunc("POST /api/v1/key", s.limited(s.tries, func(w http.ResponseWriter, r *http.Request) {
		var in struct{ Code, Verifier string }
		if !read(w, r, &in) {
			return
		}
		h, is := s.codes.take(in.Code, in.Verifier, s.address)
		if h.add != nil && is { // (one more way into the account whose key the page has: only it can say which one)
			if me := s.accounts.of(r); me == nil {
				is = false
			} else if key, err := h.add(me.ID); err != nil {
				fail(w, http.StatusConflict, "That account already belongs to another player here.")
				return
			} else {
				s.accounts.signOut(r) // (the key before)
				h.key = key
			}
		}
		if !is {
			fail(w, http.StatusForbidden, "Signing in took too long or began in another tab. Try again.")
			return
		}
		answer(w, h.key)
	}))
	mux.HandleFunc("POST /api/v1/setup", s.limited(s.tries, func(w http.ResponseWriter, r *http.Request) {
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
	mux.HandleFunc("POST /api/v1/discord", func(w http.ResponseWriter, r *http.Request) {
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
	mux.HandleFunc("GET /api/v1/admin", admin(func(w http.ResponseWriter, r *http.Request, u *account) { answer(w, s.overview(u)) }))
	mux.HandleFunc("POST /api/v1/admin/accounts/{id}", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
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
	mux.HandleFunc("POST /api/v1/admin/options", admin(func(w http.ResponseWriter, r *http.Request, u *account) {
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
	mux.HandleFunc("POST /api/v1/name", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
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
	mux.HandleFunc("POST /api/v1/ask", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		if err := s.accounts.ask(u.ID); err != nil {
			fail(w, http.StatusConflict, err.Error())
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("GET /api/v1/games", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		answer(w, map[string]any{"games": s.games.list(u, r.URL.Query().Get("game"))})
	}))
	mux.HandleFunc("GET /api/v1/games/{id}/referee", s.limited(s.tries, func(w http.ResponseWriter, r *http.Request) { // (for its program, which has only the key)
		if g := s.games.get(r.PathValue("id")); g == nil || !s.games.referees(g, keyOf(r)) {
			fail(w, http.StatusForbidden, "This is not the key of the game's referee, or the game has not started.")
		} else {
			answer(w, map[string]any{"name": g.Settings.Name, "mod": g.Settings.Mod, "label": g.Settings.ModLabel, "core": g.Settings.ModCore, "rules": g.Settings.Rules, "version": g.Settings.Version, "edition": s.games.edition(g)})
		}
	}))
	s.saveWays(mux)
	mux.HandleFunc("POST /api/v1/forget", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		if err := s.forget(u.ID); err != nil {
			fail(w, http.StatusConflict, err.Error())
			return
		}
		s.cookie(w, "oc4-session", "", -1)
		answer(w, true)
	}))
	mux.HandleFunc("GET /api/v1/games/{id}/leaders", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		if g := s.games.get(r.PathValue("id")); g == nil {
			fail(w, http.StatusNotFound, "This game is not here any more.")
		} else {
			answer(w, g.Lists.Civs)
		}
	}))
	mux.HandleFunc("POST /api/v1/games", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		var in struct {
			settings
			Lists lists
		}
		if !readUpTo(w, r, &in, 64<<10) {
			return
		}
		if s.accounts.creates(u) != "yes" {
			fail(w, http.StatusForbidden, "An administrator has to let you make games first.")
			return
		}
		g, err := s.games.create(in.settings, in.Lists, u)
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
	mux.HandleFunc("POST /api/v1/games/{id}/end", maker(func(w http.ResponseWriter, g *game) {
		s.games.remove(g)
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/start", maker(func(w http.ResponseWriter, g *game) {
		if err := s.games.begin(g, true); err != nil {
			fail(w, http.StatusConflict, "Somebody has to take a seat first.")
		} else {
			answer(w, true)
		}
	}))
	// (another version for the game, while nobody is in it; and back)
	mux.HandleFunc("POST /api/v1/games/{id}/update", s.signed(func(w http.ResponseWriter, r *http.Request, u *account) {
		var to marks
		if !read(w, r, &to) {
			return
		}
		maker(func(w http.ResponseWriter, g *game) {
			if err := s.games.update(g, to); err != nil {
				fail(w, http.StatusConflict, err.Error())
			} else {
				answer(w, true)
			}
		})(w, r)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/back", maker(func(w http.ResponseWriter, g *game) {
		if err := s.games.goBack(g); err != nil {
			fail(w, http.StatusConflict, err.Error())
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
	s.refereeWays(mux, player)
	s.substituteWays(mux, player)
	mux.HandleFunc("POST /api/v1/games/{id}/sit", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if err := s.games.sit(g, u.ID, in.Seat, in.Name, in.Civ, in.Leader); err != nil {
			fail(w, http.StatusConflict, err.Error())
			return
		}
		s.accounts.called(u.ID, strings.Join(strings.Fields(in.Name), " "))
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/stand", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if mine, _ := s.games.place(g, u.ID); in.Seat != mine && !g.runs(u) {
			fail(w, http.StatusForbidden, "This is not your seat.")
			return
		}
		s.games.stand(g, in.Seat)
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/v1/games/{id}/enter", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) {
		if mine, _ := s.games.place(g, u.ID); mine < 0 && !same(s.games.judge(g), u.ID) {
			fail(w, http.StatusForbidden, "Take a seat first.")
		} else if err := s.games.begin(g, false); err != nil {
			fail(w, http.StatusConflict, err.Error())
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("GET /api/v1/play/{id}", s.signed(s.play))
	mux.HandleFunc("GET /api/v1/play/{id}/referee", s.limited(s.tries, s.referee))
	mux.HandleFunc("GET /api/v1/watch/{id}", s.signed(s.watch))
	mux.HandleFunc("POST /api/v1/games/{id}/watch", player(func(w http.ResponseWriter, r *http.Request, u *account, g *game, in request) { // (the password, for a watcher)
		if why := s.watchRefusal(g, u); why != "" { // (the lobby says it, before the page goes to the game)
			fail(w, http.StatusForbidden, why[strings.IndexByte(why, ' ')+1:])
			return
		}
		answer(w, true)
	}))
	across := http.NewCrossOriginProtection()
	for _, p := range s.pages {
		across.AddTrustedOrigin(p)
	}
	return s.headers(s.fromPages(s.fewAtOnce(across.Handler(s.limitedWays(mux)))))
}

func (s *server) limitedWays(next http.Handler) http.Handler {
	api := s.limited(s.often, next.ServeHTTP)
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if strings.HasPrefix(r.URL.Path, "/api") {
			if !strings.HasPrefix(r.URL.Path, "/api/v1/play/") { // (who does not take the answer is cut off; a copy of the server gives itself longer)
				http.NewResponseController(w).SetWriteDeadline(time.Now().Add(20 * time.Second))
			}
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
	c, err := r.Cookie(s.accounts.cookies + "oc4-setup")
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
		if g.room != nil && g.room.count() > 0 {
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

// Only this server's own scripts run in its page, they speak to it alone, and no other page puts this one in a frame.
const policy = "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'self'; frame-ancestors 'none'"

func (s *server) headers(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		if strings.HasPrefix(s.address, "https://") { // (a browser that has been here never asks by plain http again)
			h.Set("Strict-Transport-Security", "max-age=31536000")
		}
		h.Set("Cross-Origin-Opener-Policy", "same-origin")
		h.Set("Content-Security-Policy", policy)
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("X-Frame-Options", "DENY")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("Cache-Control", "private, no-cache") // (private: Cloudflare would keep scripts, and tell browsers to for four hours)
		next.ServeHTTP(w, r)
	})
}

// A page whose scripts and styles are asked for by their content too, as tools/server/versions.mjs does: no older one is taken for them.
func versioned(folder fs.FS, name string) []byte {
	text, _ := fs.ReadFile(folder, name)
	return regexp.MustCompile(`(src|href)="([a-z]+\.(js|css))"`).ReplaceAllFunc(text, func(found []byte) []byte {
		at := bytes.Split(found, []byte{'"'})
		file, err := fs.ReadFile(folder, string(at[1]))
		if err != nil {
			return found
		}
		return fmt.Appendf(nil, "%s\"%s?v=%x\"", at[0], at[1], sha256.Sum256(file))
	})
}

// (Lax: a player comes back from Steam or Discord with it, but no other page can do anything with it)
func (s *server) cookie(w http.ResponseWriter, name, value string, last time.Duration) {
	age := int(last / time.Second)
	if last < 0 {
		age = -1
	}
	http.SetCookie(w, &http.Cookie{Name: s.accounts.cookies + name, Value: value, Path: "/", HttpOnly: true, SameSite: http.SameSiteLaxMode,
		Secure: strings.HasPrefix(s.address, "https://"), MaxAge: age})
}

func read(w http.ResponseWriter, r *http.Request, into any) bool { return readUpTo(w, r, into, 16<<10) }

func readUpTo(w http.ResponseWriter, r *http.Request, into any, most int64) bool {
	if err := json.NewDecoder(http.MaxBytesReader(w, r.Body, most)).Decode(into); err != nil {
		fail(w, http.StatusBadRequest, "The request could not be read.")
		return false
	}
	return true
}

func answer(w http.ResponseWriter, what any) {
	w.Header().Set("Content-Type", "application/json")
	to := json.NewEncoder(w)
	to.SetEscapeHTML(false) // (six times as long, and nobody reads this as HTML)
	to.Encode(what)
}

func fail(w http.ResponseWriter, code int, why string) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	json.NewEncoder(w).Encode(map[string]string{"error": why})
}

// Somebody wants to be forgotten: their account, their saved games, their name in games. A game they made goes on for the others in it.
func (s *server) forget(id string) error {
	if err := s.accounts.forget(id); err != nil {
		return err
	}
	s.games.cut(id)
	s.games.mu.Lock()
	all := slices.Clone(s.games.all)
	s.games.mu.Unlock()
	for _, g := range all {
		if number, _ := s.games.place(g, id); number >= 0 {
			s.games.stand(g, number)
		}
		if same(s.games.judge(g), id) {
			s.games.unjudged(g)
		}
		s.games.mu.Lock()
		theirs := g.Maker == id
		empty := !slices.ContainsFunc(g.Seats, func(p seat) bool { return p.Owner != "" })
		g.In = slices.DeleteFunc(g.In, func(who string) bool { return who == id })
		g.Knew = slices.DeleteFunc(g.Knew, func(who string) bool { return who == id })
		g.Played = slices.DeleteFunc(g.Played, func(who string) bool { return who == id })
		if theirs {
			g.Maker = ""
		}
		s.games.keep(g)
		s.games.mu.Unlock()
		if theirs && empty {
			s.games.remove(g)
		}
	}
	s.games.saving.Lock()
	defer s.games.saving.Unlock()
	return os.RemoveAll(s.games.savesOf(id))
}
