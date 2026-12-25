// oc4server: a multiplayer server for the browser version. It hands out the page, keeps a list of games to join (the lobby),
// and runs each game as a program of its own with no player (oc4core --serve). Players' browsers reach their game through one
// WebSocket, so a single address is all that has to be let in: this computer's, a tunnel's, a rented server's.
package main

import (
	"context"
	"embed"
	"encoding/binary"
	"encoding/json"
	"flag"
	"fmt"
	"io/fs"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"path/filepath"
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
	games *games
	key   string // who has it may make and end games
	web   string
}

func main() {
	listen := flag.String("listen", "127.0.0.1:8710", "where the server listens")
	data := flag.String("data", "", "the folder it keeps its games in")
	game := flag.String("game", "", "the game's program, oc4core")
	civ4 := flag.String("civ4", "", "the folder of Civilization IV: Beyond the Sword")
	web := flag.String("web", "", "the folder of the browser version (openciv4.html)")
	modFolder := flag.String("mods", "", "a folder with mods: those packed for the browser version can be played")
	idle := flag.Duration("idle", 10*time.Minute, "a game nobody is in is saved and put away after so long")
	most := flag.Int("most", 8, "games that may run at once")
	flag.Parse()
	for _, needed := range []string{*data, *game, *civ4, *web} {
		if needed == "" {
			log.Fatal("needed: --data, --game, --civ4, --web")
		}
	}
	if err := os.MkdirAll(*data, 0o700); err != nil {
		log.Fatal(err)
	}
	key, err := hostKey(filepath.Join(*data, "host-key"))
	if err != nil {
		log.Fatal(err)
	}
	mods, err := readMods(*data, *game, *civ4, *modFolder, *web)
	if err != nil {
		log.Fatal(err)
	}
	all, err := openGames(*data, *game, *civ4, mods, *idle, *most)
	if err != nil {
		log.Fatal(err)
	}
	s := &server{games: all, key: key, web: *web}
	listener, err := net.Listen("tcp", *listen)
	if err != nil {
		log.Fatal(err)
	}
	h := &http.Server{Handler: s.handler(), ReadHeaderTimeout: 10 * time.Second}
	stop, done := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer done()
	go func() {
		<-stop.Done()
		h.Close()
	}()
	at := strings.Replace(listener.Addr().String(), "127.0.0.1", "localhost", 1)
	fmt.Printf("The lobby:              http://%s/\nTo make and end games:  http://%s/#host=%s\n", at, at, key)
	if err := h.Serve(listener); err != http.ErrServerClosed {
		log.Print(err)
	}
	all.close()
}

func hostKey(file string) (string, error) {
	if b, err := os.ReadFile(file); err == nil && len(b) >= 20 {
		return strings.TrimSpace(string(b)), nil
	}
	key := random()
	return key, os.WriteFile(file, []byte(key), 0o600)
}

func (s *server) handler() http.Handler {
	mux := http.NewServeMux()
	lobby, _ := fs.Sub(page, "page")
	mux.Handle("GET /{$}", http.FileServerFS(lobby))
	mux.Handle("GET /lobby.js", http.FileServerFS(lobby))
	mux.Handle("GET /", http.FileServer(noLists{http.Dir(s.web)}))
	mux.HandleFunc("GET /api/games", func(w http.ResponseWriter, r *http.Request) {
		answer(w, map[string]any{"host": s.isHost(r), "games": s.games.list(r, s.isHost(r))})
	})
	mux.HandleFunc("GET /api/mods", func(w http.ResponseWriter, r *http.Request) { answer(w, s.games.mods) })
	mux.HandleFunc("POST /api/host", func(w http.ResponseWriter, r *http.Request) {
		var in struct{ Key string }
		if !read(w, r, &in) {
			return
		}
		if !same(in.Key, s.key) {
			fail(w, http.StatusForbidden, "This is not the server's host key.")
			return
		}
		cookie(w, r, "oc4-host", s.key)
		answer(w, true)
	})
	mux.HandleFunc("POST /api/games", s.hostOnly(func(w http.ResponseWriter, r *http.Request) {
		var in settings
		if !read(w, r, &in) {
			return
		}
		g, err := s.games.create(in)
		if err != nil {
			fail(w, http.StatusBadRequest, err.Error())
			return
		}
		cookie(w, r, "oc4-game-"+g.ID, g.Ticket)
		answer(w, g.ID)
	}))
	mux.HandleFunc("POST /api/games/{id}/end", s.hostOnly(func(w http.ResponseWriter, r *http.Request) {
		if g := s.games.get(r.PathValue("id")); g != nil {
			s.games.remove(g)
		}
		answer(w, true)
	}))
	// (a player: who has been let in, with the password if the game has one)
	player := func(do func(w http.ResponseWriter, r *http.Request, g *game, in request)) http.HandlerFunc {
		return func(w http.ResponseWriter, r *http.Request) {
			var in request
			if !read(w, r, &in) {
				return
			}
			g := s.games.get(r.PathValue("id"))
			if g == nil {
				fail(w, http.StatusNotFound, "This game is not here any more.")
				return
			}
			if !s.isHost(r) && !g.entered(r) {
				if ok, wait := g.password(in.Password); wait {
					fail(w, http.StatusTooManyRequests, "Too many wrong passwords. Try again in a minute.")
					return
				} else if !ok {
					fail(w, http.StatusForbidden, "The password is not right.")
					return
				}
			}
			if !g.entered(r) {
				cookie(w, r, "oc4-game-"+g.ID, g.Ticket)
			}
			do(w, r, g, in)
		}
	}
	mux.HandleFunc("POST /api/games/{id}/sit", player(func(w http.ResponseWriter, r *http.Request, g *game, in request) {
		who := playerOf(r)
		if who == "" {
			who = random()
			cookie(w, r, "oc4-player", who)
		}
		if err := s.games.sit(g, who, in.Seat, in.Name, in.Civ, in.Leader); err != nil {
			fail(w, http.StatusConflict, err.Error())
			return
		}
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/games/{id}/stand", player(func(w http.ResponseWriter, r *http.Request, g *game, in request) {
		mine, _ := s.games.place(g, playerOf(r))
		if in.Seat != mine && !s.isHost(r) {
			fail(w, http.StatusForbidden, "This is not your seat.")
			return
		}
		s.games.stand(g, in.Seat)
		answer(w, true)
	}))
	mux.HandleFunc("POST /api/games/{id}/start", s.hostOnly(func(w http.ResponseWriter, r *http.Request) {
		if g := s.games.get(r.PathValue("id")); g == nil {
			fail(w, http.StatusNotFound, "This game is not here any more.")
		} else if err := s.games.begin(g, true); err != nil {
			fail(w, http.StatusConflict, "Somebody has to take a seat first.")
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("POST /api/games/{id}/enter", player(func(w http.ResponseWriter, r *http.Request, g *game, in request) {
		if mine, _ := s.games.place(g, playerOf(r)); mine < 0 {
			fail(w, http.StatusForbidden, "Take a seat first.")
		} else if err := s.games.begin(g, false); err != nil {
			fail(w, http.StatusConflict, err.Error())
		} else if err := s.games.wake(r.Context(), g); err != nil {
			fail(w, http.StatusServiceUnavailable, err.Error())
		} else {
			answer(w, true)
		}
	}))
	mux.HandleFunc("GET /play/{id}", s.play)
	return headers(http.NewCrossOriginProtection().Handler(mux))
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
func (s *server) play(w http.ResponseWriter, r *http.Request) {
	g := s.games.get(r.PathValue("id"))
	if g == nil || !g.entered(r) {
		fail(w, http.StatusForbidden, "Enter the game in the lobby first.")
		return
	}
	number, who := s.games.place(g, playerOf(r))
	if number < 0 || s.games.begin(g, false) != nil {
		fail(w, http.StatusForbidden, "Take a seat in the lobby first.")
		return
	}
	if err := s.games.wake(r.Context(), g); err != nil {
		fail(w, http.StatusServiceUnavailable, err.Error())
		return
	}
	link, err := net.DialTimeout("tcp", g.address(), 5*time.Second)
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
	for {
		_, b, err := socket.Read(ctx)
		if err != nil {
			return
		}
		if _, err := link.Write(b); err != nil {
			return
		}
	}
}

func (s *server) isHost(r *http.Request) bool {
	c, err := r.Cookie("oc4-host")
	return err == nil && same(c.Value, s.key)
}

func playerOf(r *http.Request) string {
	if c, err := r.Cookie("oc4-player"); err == nil && len(c.Value) >= 20 {
		return c.Value
	}
	return ""
}

func (s *server) hostOnly(do http.HandlerFunc) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if !s.isHost(r) {
			fail(w, http.StatusForbidden, "Only the server's host can do this.")
			return
		}
		do(w, r)
	}
}

// What the program needs to run threads (SharedArrayBuffer), and that no other page puts this one in a frame.
func headers(next http.Handler) http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		h := w.Header()
		h.Set("Cross-Origin-Opener-Policy", "same-origin")
		h.Set("Cross-Origin-Embedder-Policy", "require-corp")
		h.Set("X-Content-Type-Options", "nosniff")
		h.Set("X-Frame-Options", "SAMEORIGIN")
		h.Set("Referrer-Policy", "no-referrer")
		h.Set("Cache-Control", "no-cache")
		next.ServeHTTP(w, r)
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

func cookie(w http.ResponseWriter, r *http.Request, name, value string) {
	http.SetCookie(w, &http.Cookie{Name: name, Value: value, Path: "/", HttpOnly: true, SameSite: http.SameSiteStrictMode,
		Secure: r.TLS != nil || r.Header.Get("X-Forwarded-Proto") == "https", MaxAge: 180 * 24 * 3600})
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
