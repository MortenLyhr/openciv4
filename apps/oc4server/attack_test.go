package main

import (
	"context"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"io"
	"log"
	"net/http"
	"os"
	"strings"
	"testing"
	"time"

	"github.com/coder/websocket"
)

// What a security review found (2026-12-26), so that it stays away.

func TestNoStandstill(t *testing.T) { // (a host's words and strangers' looks at the list took two locks in opposite order)
	s, _, open := setUp(t)
	s.often = newLimiter(1e9, time.Nanosecond)
	a := open()
	a.setsUp(s)
	a.signsIn("steam", "/")
	var id string
	json.Unmarshal([]byte(a.wants("/api/v1/games", strings.Replace(aGame, `"Seats":2`, `"Seats":1`, 1), 200)), &id)
	a.wants("/api/v1/games/"+id+"/sit", `{"Seat":0,"Name":"A"}`, 200)
	c, _, err := websocket.Dial(context.Background(), "ws"+strings.TrimPrefix(a.at, "http")+"/api/v1/play/"+id, &websocket.DialOptions{HTTPClient: a.Client})
	if err != nil {
		t.Fatal(err)
	}
	defer c.CloseNow()
	says := func(line string) error {
		b := binary.LittleEndian.AppendUint32([]byte{kindOrder, 0, 0, 0, 0}, uint32(len(line)))
		return c.Write(context.Background(), websocket.MessageBinary, append(b, line...))
	}
	go func() {
		for {
			if _, _, err := c.Read(context.Background()); err != nil {
				return
			}
		}
	}()
	says("stand none")
	says("stand hosting 1")
	go func() {
		for says(`status {"turn":7}`) == nil {
			time.Sleep(11 * time.Millisecond) // (as often as it is let)
		}
	}()
	stranger := &http.Client{Timeout: 5 * time.Second}
	for range 3000 {
		r, err := stranger.Get(a.at + "/api/v1/games")
		if err != nil {
			t.Fatal(err)
		}
		io.Copy(io.Discard, r.Body)
		r.Body.Close()
	}
}

func TestRefereeOnly(t *testing.T) {
	x := sitDown(t, 2)
	x.game.Settings.Referee = true
	a := x.comes(0, "none")
	x.says(a, "stand hosting 1")
	x.says(a, "save 5 3")
	x.hear(a, kindData, 0, []byte("bad"))
	if x.host != -1 || x.save != nil {
		t.Fatal("a player hosts", x.host)
	}
	silent := &guest{seat: refereeSeat, name: "Referee", out: newOutbox(), end: func() {}}
	x.join(silent) // (has not said how it stands)
	x.later(hostLoad + time.Second)
	if x.host != -1 {
		t.Fatal("a player hosts", x.host)
	}
	x.says(silent, "stand none")
	x.later(hostLoad + time.Second) // (takes long)
	if x.host != refereeSeat {
		t.Fatal("the referee does not host", x.host)
	}
	x.says(silent, "stand hosting 1")
	x.says(silent, "give 0")
	if x.host != refereeSeat {
		t.Fatal("given away")
	}
}

func TestFlood(t *testing.T) {
	x, a, b, _ := playing(t)
	x.says(b, "reach")
	m := message(1, strings.Repeat("x", 60000))
	n := 0
	for ; x.hear(b, kindData, 1, m); n++ {
	}
	if a.out.ended || n < 5 || n > 100 {
		t.Fatal("not the sender's trouble", n, a.out.ended)
	}
	a.out.heard()
	if !x.hear(b, kindData, 1, m) {
		t.Fatal("still held against them once it has gone out")
	}
	x, a, b, _ = playing(t)
	for n = 0; x.hear(b, kindOrder, 0, []byte("reach")); n++ {
	}
	if a.out.ended || n > 3000 || len(a.out.heard()) > 100 {
		t.Fatal("reach", n)
	}
	// saves: nothing kept of a player's who does not host, and none is emptied
	x, a, b, _ = playing(t)
	x.save = []byte("good")
	x.says(b, fmt.Sprintf("save 1 %d", turnMost))
	x.hear(b, kindData, 0, make([]byte, pieceMost))
	if len(b.saving) != 0 {
		t.Fatal("kept")
	}
	if x.hear(a, kindData, 0, nil) || string(x.save) != "good" {
		t.Fatal("the save is gone")
	}
	x.says(a, "save 1 100000")
	x.hear(a, kindData, 0, make([]byte, 50000))
	before := allWaits.Load()
	x.leave(a)
	if allWaits.Load() > before-50000 {
		t.Fatal("a save that never came is still counted")
	}
}

// What the review of 2026-12-27 found.

func TestSavesOneAtATime(t *testing.T) { // (thirty uploads that never ended held 16 MB each)
	s, _, open := setUp(t)
	a := open()
	a.setsUp(s)
	a.signsIn("steam", "/")
	at := fmt.Sprintf("/api/v1/saves?path=single/a.CivBeyondSwordSave&time=%d", time.Now().UnixMilli())
	slow, feed := io.Pipe()
	defer feed.Close()
	r, _ := http.NewRequest("POST", a.at+at, slow)
	r.ContentLength = 1000
	ended := make(chan int, 1)
	go func() {
		code := 0
		if answer, err := a.Do(r); err == nil {
			code = answer.StatusCode
			answer.Body.Close()
		}
		ended <- code
	}()
	feed.Write(make([]byte, 999)) // (never the last byte)
	for i := 0; s.saving.at(s.accounts.all[0].ID) == 0 && i < 200; i++ {
		time.Sleep(10 * time.Millisecond)
	}
	a.wants(at, "a save", 429)
	feed.Write([]byte{0})
	feed.Close()
	if code := <-ended; code != 200 {
		t.Fatal("the slow one", code)
	}
	a.wants(at, "a save", 200)
	if ownSaveWait > 3*time.Minute {
		t.Fatal("an upload may take", ownSaveWait)
	}
}

func TestNoLinesInTheLog(t *testing.T) {
	s, _, open := setUp(t)
	var said strings.Builder
	log.SetOutput(&said)
	defer log.SetOutput(os.Stderr)
	a := open()
	a.setsUp(s)
	a.CheckRedirect = func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }
	answer, err := a.Get(a.at + "/api/v1/signin/steam")
	if err != nil {
		t.Fatal(err)
	}
	_, state, _ := strings.Cut(answer.Header.Get("Location"), "state%3D")
	state, _, _ = strings.Cut(state, "&")
	answer, err = a.Get(a.at + "/signin/x%0Agame%20FAKE/back?state=" + state)
	if err != nil || answer.StatusCode != 404 || strings.Contains(said.String(), "FAKE") {
		t.Fatal(err, answer.StatusCode, said.String())
	}
	if answer, _ = a.Get(a.at + "/api/v1/signin/x%0Ay"); answer.StatusCode != 404 {
		t.Fatal(answer.StatusCode)
	}
}

func TestStaysOnHTTPS(t *testing.T) {
	s, _, open := setUp(t)
	a := open()
	if answer, _ := a.Get(a.at + "/"); answer.Header.Get("Strict-Transport-Security") != "" {
		t.Fatal("said on plain http")
	}
	s.address = "https://games.example"
	if answer, _ := a.Get(a.at + "/"); !strings.HasPrefix(answer.Header.Get("Strict-Transport-Security"), "max-age=") {
		t.Fatal("not said")
	}
}

func TestStatusIsNames(t *testing.T) {
	g := &game{}
	g.said(`{"turn":3,"seats":[{"seat":0,"civ":"Rome","leader":"Julius","state":"here"}]}`)
	if g.status == nil || g.status.Turn != 3 {
		t.Fatal("not taken")
	}
	g.said(`{"turn":4,"seats":[{"seat":0,"civ":"` + strings.Repeat("x", 61) + `"}]}`)
	g.said(`{"turn":5,"seats":[{"seat":0,"leader":"a\nb"}]}`)
	if g.status.Turn != 3 {
		t.Fatal("taken", g.status.Turn)
	}
}
