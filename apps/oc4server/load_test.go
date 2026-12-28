package main

import (
	"bufio"
	"bytes"
	"context"
	"encoding/binary"
	"encoding/json"
	"fmt"
	"io"
	"math/rand/v2"
	"net/http"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"github.com/coder/websocket"
)

// How many games the server carries: pretended ones, all through it, against a server of its own that load.sh starts in a container.
// Never against one that people use. Skipped unless OC4_LOAD says where that server is.
//
// The messages are those of apps/oc4core/Net.cpp and Door.h: every 33 ms the host sends each player a frame (8 bytes), each player answers
// with a word (16 bytes), one more at every 4th and 31st frame; each message is two pieces, its head and the rest. The host does not run
// more than 8 frames ahead of the slowest player. Each turn: everybody's checksum, and the host's save.

func number(name string, usual int) int {
	if n, err := strconv.Atoi(os.Getenv(name)); err == nil {
		return n
	}
	return usual
}

const (
	loadSeats    = 4
	loadAccounts = 1500
	frameTime    = 33 * time.Millisecond
	mostLead     = 8
)

func loadKey(i int) string  { return fmt.Sprintf("LOADKEY%05d", i) }
func loadFrom(i int) string { return fmt.Sprintf("10.%d.%d.7", i/250, i%250) }

// The players, written into a new server's data.
func TestLoadData(t *testing.T) {
	folder := os.Getenv("OC4_LOAD_DATA")
	if folder == "" {
		t.Skip("only for load.sh")
	}
	s, _, err := openData(folder)
	if err != nil {
		t.Fatal(err)
	}
	defer s.close()
	all := contents{Options: options{Creates: "all", Made: 3, Running: 1}}
	now := time.Now()
	for i := range loadAccounts {
		all.Accounts = append(all.Accounts, &account{ID: random(), Name: fmt.Sprint("Load ", i), Steam: fmt.Sprintf("7656119%010d", i), Admin: i == loadAccounts-1, Since: now, Seen: now,
			Sessions: map[string]time.Time{"page:" + hashOf(loadKey(i)): now.Add(signedIn)}})
	}
	if err := s.write(all); err != nil {
		t.Fatal(err)
	}
}

type delays struct {
	mu  sync.Mutex
	all []time.Duration
}

func (d *delays) add(t time.Duration) { d.mu.Lock(); d.all = append(d.all, t); d.mu.Unlock() }

func (d *delays) String() string {
	d.mu.Lock()
	defer d.mu.Unlock()
	if len(d.all) == 0 {
		return "none"
	}
	slices.Sort(d.all)
	at := func(part float64) time.Duration {
		return d.all[int(part*float64(len(d.all)-1))].Round(10 * time.Microsecond)
	}
	return fmt.Sprintf("n=%d median=%v p99=%v p99.9=%v worst=%v", len(d.all), at(0.5), at(0.99), at(0.999), at(1))
}

type load struct {
	*testing.T
	at        string
	client    *http.Client
	measures  atomic.Bool
	ends      atomic.Bool
	down, up  delays // (host to player, player to host)
	late      delays // (this program itself behind its time: not the server's)
	frames    atomic.Int64
	held      atomic.Int64 // frames the host held back for a slow player
	dropped   atomic.Int64
	saves     atomic.Int64
	bytesSent atomic.Int64
}

func (l *load) ask(who int, from, method, path, body string) (int, string, error) {
	r, _ := http.NewRequest(method, l.at+path, strings.NewReader(body))
	r.Header.Set("Origin", "https://openciv4.org")
	r.Header.Set("CF-Connecting-IP", from)
	if method == "OPTIONS" {
		r.Header.Set("Access-Control-Request-Method", "GET")
	} else {
		r.Header.Set("Authorization", "Bearer "+loadKey(who))
	}
	if method == "POST" {
		r.Header.Set("Content-Type", "application/json")
	}
	a, err := l.client.Do(r)
	if err != nil {
		return 0, "", err
	}
	defer a.Body.Close()
	text, err := io.ReadAll(a.Body)
	return a.StatusCode, string(text), err
}

func (l *load) must(who int, path, body string) string {
	code, text, err := l.ask(who, loadFrom(who), "POST", path, body)
	if err != nil || code != 200 {
		l.Fatal(path, code, text, err)
	}
	return text
}

// A game as the custom game screen makes it, with its players in their seats. The first is number `first` of the accounts.
func (l *load) makes(first, sit int) string {
	named := func(kind string, n int) string {
		all := []string{}
		for i := range n {
			all = append(all, fmt.Sprintf(`{"type":"%s_%d","name":"Its name %d"}`, kind, i, i))
		}
		return "[" + strings.Join(all, ",") + "]"
	}
	choices := []string{}
	for i := range 24 {
		choices = append(choices, fmt.Sprintf(`"GAMEOPTION_NUMBER_%d":%v`, i, i%3 == 0))
	}
	var id string
	json.Unmarshal([]byte(l.must(first, "/api/v1/games", fmt.Sprintf(`{"Name":"Load game %d","Map":"Terra","Size":"WORLDSIZE_1","Speed":"GAMESPEED_1","Difficulty":"HANDICAP_1","Seats":%d,"Civs":7,"Timer":-1,"Through":true,
		"Rules":"203f74d93e9740b6","Version":"0.10.0","Options":{%s},"Victories":["VICTORY_SCORE","VICTORY_TIME","VICTORY_CONQUEST","VICTORY_DOMINATION","VICTORY_CULTURAL","VICTORY_SPACE_RACE","VICTORY_DIPLOMATIC"],
		"Lists":{"maps":["Terra"],"sizes":%s,"speeds":%s,"difficulties":%s}}`, first, loadSeats, strings.Join(choices, ","), named("WORLDSIZE", 6), named("GAMESPEED", 4), named("HANDICAP", 9)))), &id)
	for seat := range sit {
		l.must(first+seat, "/api/v1/games/"+id+"/sit", fmt.Sprintf(`{"Seat":%d,"Name":"Load %d"}`, seat, first+seat))
	}
	return id
}

func (l *load) dial(who int, game string) (*websocket.Conn, *http.Response, error) {
	late, done := context.WithTimeout(context.Background(), 20*time.Second)
	defer done()
	return websocket.Dial(late, "ws"+strings.TrimPrefix(l.at, "http")+"/api/v1/play/"+game, &websocket.DialOptions{HTTPClient: l.client, Subprotocols: []string{keyWord, loadKey(who)},
		HTTPHeader: http.Header{"Origin": {"https://openciv4.org"}, "CF-Connecting-IP": {loadFrom(who)}}})
}

func pieceOf(kind byte, channel uint32, data []byte) []byte {
	b := binary.LittleEndian.AppendUint32([]byte{kind}, channel)
	return append(binary.LittleEndian.AppendUint32(b, uint32(len(data))), data...)
}

func orderOf(line string) []byte { return pieceOf(kindOrder, 0, []byte(line)) }

// (one of Net.cpp's messages: Link::send gives its head and the rest to the door one after the other)
func said(channel uint32, kind byte, payload []byte) []byte {
	head := append(binary.LittleEndian.AppendUint32(nil, uint32(1+len(payload))), kind)
	b := pieceOf(kindData, channel, head)
	for part := range bytesOf(payload, pieceMost) {
		b = append(b, pieceOf(kindData, channel, part)...)
	}
	return b
}

func words(all ...uint32) (b []byte) {
	for _, w := range all {
		b = binary.LittleEndian.AppendUint32(b, w)
	}
	return b
}

type linked struct {
	l       *load
	conn    *websocket.Conn
	writing sync.Mutex
	parts   map[uint32][]byte
}

func (p *linked) send(b []byte) bool {
	p.writing.Lock()
	defer p.writing.Unlock()
	if p.l.measures.Load() {
		p.l.bytesSent.Add(int64(len(b)))
	}
	for part := range bytesOf(b, 256<<10) { // (WebLink.cpp)
		late, done := context.WithTimeout(context.Background(), 30*time.Second)
		err := p.conn.Write(late, websocket.MessageBinary, part)
		done()
		if err != nil {
			return false
		}
	}
	return true
}

// Reads until the link ends: orders and openings as they are, the game's messages whole.
func (p *linked) reads(order func(string), opened func(uint32), message func(channel uint32, kind byte, payload []byte)) {
	in := bufio.NewReaderSize(websocket.NetConn(context.Background(), p.conn, websocket.MessageBinary), 64<<10)
	p.parts = map[uint32][]byte{}
	head := make([]byte, 9)
	for {
		if _, err := io.ReadFull(in, head); err != nil {
			break
		}
		channel, data := binary.LittleEndian.Uint32(head[1:]), make([]byte, binary.LittleEndian.Uint32(head[5:]))
		if _, err := io.ReadFull(in, data); err != nil {
			break
		}
		switch {
		case head[0] == kindOrder && string(data) == "beat":
			go p.send(orderOf("beat"))
		case head[0] == kindOrder:
			order(string(data))
		case head[0] == kindOpened:
			opened(channel)
		case head[0] == kindData && channel != 0:
			b := append(p.parts[channel], data...)
			for len(b) >= 5 && len(b) >= 4+int(binary.LittleEndian.Uint32(b)) {
				n := 4 + int(binary.LittleEndian.Uint32(b))
				message(channel, b[4], b[5:n])
				b = b[n:]
			}
			p.parts[channel] = slices.Clone(b)
		}
	}
	if !p.l.ends.Load() {
		p.l.dropped.Add(1)
	}
}

// One game until the test ends; `up` is told once all its players are in it.
func (l *load) plays(first int, id string, save []byte, turnLeast, turnMost time.Duration, up *sync.WaitGroup) {
	var sent [1024]atomic.Int64 // (when a frame was due, by its number)
	began := time.Now()
	type player struct {
		linked
		said  [1024]atomic.Int64
		acked atomic.Uint32
	}
	links := make([]*player, loadSeats)
	link := func(seat int) *player {
		c, a, err := l.dial(first+seat, id)
		if err != nil {
			text := ""
			if a != nil {
				b, _ := io.ReadAll(a.Body)
				text = string(b)
			}
			l.Errorf("game of %d, seat %d: %v %s", first, seat, err, text)
			return nil
		}
		c.SetReadLimit(1 << 20)
		return &player{linked: linked{l: l, conn: c}}
	}
	host := link(0)
	if host == nil {
		for range loadSeats - 1 {
			up.Done()
		}
		return
	}
	links[0] = host
	var mu sync.Mutex
	channels := map[uint32]*player{} // (of the host's)
	waiting := make(chan *player, loadSeats)
	hosts := make(chan bool, 1)
	go host.reads(func(line string) {
		if strings.HasPrefix(line, "begin ") {
			hosts <- true
		}
	}, func(channel uint32) {
		p := <-waiting // (they come one after the other)
		mu.Lock()
		channels[channel] = p
		mu.Unlock()
		host.send(said(channel, 2, save)) // (the game, for who joins)
	}, func(channel uint32, kind byte, payload []byte) {
		if kind != 5 || len(payload) != 16 || binary.LittleEndian.Uint32(payload[4:]) != 0 {
			return
		}
		mu.Lock()
		p := channels[channel]
		mu.Unlock()
		frame := binary.LittleEndian.Uint32(payload)
		if at := p.said[frame%1024].Load(); l.measures.Load() {
			l.up.add(time.Duration(int64(time.Since(began)) - at))
		}
		p.acked.Store(frame + 1)
	})
	host.send(orderOf("stand none"))
	<-hosts
	host.send(orderOf("stand hosting 1"))
	for seat := 1; seat < loadSeats; seat++ {
		p := link(seat)
		if p == nil {
			up.Done()
			continue
		}
		links[seat] = p
		var mine atomic.Uint32
		in := make(chan bool, 1)
		waiting <- p
		go p.reads(func(line string) {
			if strings.HasPrefix(line, "role ") && mine.Load() == 0 {
				p.send(orderOf("reach"))
			}
		}, func(channel uint32) { mine.Store(channel); p.send(orderOf("stand playing")) }, func(channel uint32, kind byte, payload []byte) {
			if kind == 2 {
				in <- true
				return
			} else if kind != 4 {
				return
			}
			now, frame := time.Since(began), binary.LittleEndian.Uint32(payload)
			if l.measures.Load() {
				l.down.add(now - time.Duration(sent[frame%1024].Load()))
			}
			b := []byte{}
			if frame%31 == 0 {
				b = append(b, said(channel, 5, words(frame, 1, 12345, 0))...)
			}
			if frame%4 == 0 {
				b = append(b, said(channel, 5, words(frame, 2, 12345, 67890))...)
			}
			p.said[frame%1024].Store(int64(now))
			p.send(append(b, said(channel, 5, words(frame, 0, 0, 0))...))
		})
		p.send(orderOf("stand none"))
		select {
		case <-in:
		case <-time.After(60 * time.Second):
			l.Errorf("game of %d, seat %d does not get in", first, seat)
		}
		up.Done()
	}
	turnTime := func() time.Duration { return turnLeast + rand.N(turnMost-turnLeast+1) }
	next, frame, turn, over := time.Now(), uint32(1), 1, time.Now().Add(rand.N(turnMost))
	for !l.ends.Load() {
		next = next.Add(frameTime)
		time.Sleep(time.Until(next))
		behind := time.Since(next)
		if l.measures.Load() {
			l.late.add(behind)
		}
		if behind > 10*frameTime {
			next = time.Now()
		}
		mu.Lock()
		slowest := frame
		for _, p := range channels {
			slowest = min(slowest, max(p.acked.Load(), 1))
		}
		b := []byte{}
		if l.measures.Load() {
			l.frames.Add(1)
		}
		if frame >= slowest+mostLead {
			if l.measures.Load() {
				l.held.Add(1)
			}
		} else {
			sent[frame%1024].Store(int64(time.Since(began)))
			about := words(frame, 0)
			if frame%15 == 0 { // (somebody's order, now and then)
				about = append(append(words(frame, 1, 32), make([]byte, 32)...), words(1, frame)...)
			}
			for channel := range channels {
				b = append(b, said(channel, 4, about)...)
				if frame%30 == 0 {
					b = append(b, said(channel, 20, make([]byte, 60))...)
				}
			}
			frame++
		}
		mu.Unlock()
		if time.Now().After(over) { // (a turn: Door::giveSave and its checksum)
			b = append(b, orderOf(fmt.Sprintf("save %d %d", turn, len(save)))...)
			for part := range bytesOf(save, pieceMost) {
				b = append(b, pieceOf(kindData, 0, part)...)
			}
			for _, p := range links {
				if p != nil {
					line := orderOf(fmt.Sprintf("check %d %d %016x", turn, frame, turn))
					if p == host {
						b = append(b, line...)
					} else {
						go p.send(line)
					}
				}
			}
			b = append(b, orderOf(fmt.Sprintf(`status {"turn":%d,"seats":[{"seat":0,"score":100,"civ":"Rome","leader":"Caesar","state":"here"},{"seat":1,"score":100,"civ":"Rome","leader":"Caesar","state":"here"}]}`, turn))...)
			turn++
			over = time.Now().Add(turnTime())
			if l.measures.Load() {
				l.saves.Add(1)
			}
		}
		if len(b) > 0 && !host.send(b) {
			break
		}
	}
	for _, p := range links {
		if p != nil {
			p.conn.CloseNow()
		}
	}
}

// People who come within a minute and look at the list, as tools/wasm/servers.js does: who they are and the list, then the list every
// 3 seconds and every 15 who they are.
func (l *load) people(many, first int, within, stay time.Duration, oneHouse bool) func() string {
	took, codes, size := &delays{}, map[int]int{}, atomic.Int64{}
	var mu sync.Mutex
	var all sync.WaitGroup
	ask := func(who int, method, path string) {
		from := loadFrom(who)
		if oneHouse {
			from = "192.0.2.1"
		}
		began := time.Now()
		code, text, err := l.ask(who, from, method, path, "")
		took.add(time.Since(began))
		if err != nil {
			code = -1
		}
		size.Add(int64(len(text)))
		mu.Lock()
		codes[code]++
		mu.Unlock()
	}
	for i := range many {
		all.Go(func() {
			who := first + i
			time.Sleep(within * time.Duration(i) / time.Duration(many))
			for _, path := range []string{"/api/v1/me", "/api/v1/games"} {
				ask(who, "OPTIONS", path)
				ask(who, "GET", path)
			}
			until := time.Now().Add(stay)
			for n := 1; time.Now().Before(until) && !l.ends.Load(); n++ {
				time.Sleep(3 * time.Second)
				ask(who, "GET", "/api/v1/games")
				if n%5 == 0 {
					ask(who, "GET", "/api/v1/me")
				}
			}
		})
	}
	return func() string {
		all.Wait()
		return fmt.Sprintf("lobby: %d people, answers by code %v, %v, %.1f MB in all", many, codes, took, float64(size.Load())/1e6)
	}
}

// What the server's container takes, as the kernel counts it (load.sh gives the folder).
type container struct{ folder string }

func (c container) number(file, name string) float64 {
	b, _ := os.ReadFile(filepath.Join(c.folder, file))
	for line := range strings.Lines(string(b)) {
		words := strings.Fields(line)
		if name == "" && len(words) == 1 || len(words) == 2 && words[0] == name {
			n, _ := strconv.ParseFloat(words[len(words)-1], 64)
			return n
		}
	}
	return -1
}

func TestLoad(t *testing.T) {
	at := os.Getenv("OC4_LOAD")
	if at == "" {
		t.Skip("only for load.sh")
	}
	many, listed, visitors, lasts := number("OC4_LOAD_GAMES", 10), number("OC4_LOAD_LISTED", 0), number("OC4_LOAD_PEOPLE", 0), time.Duration(number("OC4_LOAD_SECONDS", 60))*time.Second
	l := &load{T: t, at: at, client: &http.Client{Transport: &http.Transport{MaxIdleConns: 1000, MaxIdleConnsPerHost: 200}, Timeout: 60 * time.Second}}
	save := make([]byte, number("OC4_LOAD_SAVE", 800_000))
	for i := range save {
		save[i] = byte(rand.Uint32())
	}
	least, most := time.Duration(number("OC4_LOAD_TURN_LEAST", 10))*time.Second, time.Duration(number("OC4_LOAD_TURN_MOST", 60))*time.Second
	ids := []string{}
	for i := range many + 1 {
		ids = append(ids, l.makes(i*loadSeats, loadSeats))
	}
	for i := many + 1; i < listed; i++ {
		l.makes(1000+i, 1)
	}
	var up sync.WaitGroup
	for i := range many {
		up.Add(loadSeats - 1)
		time.Sleep(100 * time.Millisecond)
		go l.plays(i*loadSeats, ids[i], save, least, most, &up)
	}
	up.Wait()
	time.Sleep(3 * time.Second)
	if c, a, err := l.dial(many*loadSeats, ids[many]); err != nil && a != nil { // (one game more)
		b, _ := io.ReadAll(a.Body)
		t.Logf("one game more: %d %s", a.StatusCode, bytes.TrimSpace(b))
	} else if err == nil {
		c.CloseNow()
	} else {
		t.Log("one game more: ", err)
	}
	box := container{os.Getenv("OC4_LOAD_CGROUP")}
	cpu, throttled, starts := box.number("cpu.stat", "usage_usec"), box.number("cpu.stat", "throttled_usec"), time.Now()
	joined := box.number("memory.peak", "")
	own, ownMost, whole := 0.0, 0.0, make(chan bool)
	go func() {
		defer close(whole)
		for !l.ends.Load() {
			own = box.number("memory.stat", "anon")
			ownMost = max(ownMost, own)
			time.Sleep(200 * time.Millisecond)
		}
	}()
	l.measures.Store(true)
	lobby := func() string { return "" }
	if visitors > 0 {
		lobby = l.people(visitors, 700, time.Minute, lasts, os.Getenv("OC4_LOAD_ONE_HOUSE") != "")
	}
	time.Sleep(lasts)
	l.measures.Store(false)
	took := time.Since(starts)
	used, waited := box.number("cpu.stat", "usage_usec")-cpu, box.number("cpu.stat", "throttled_usec")-throttled
	l.ends.Store(true)
	<-whole
	t.Logf("%d games of %d, saves of %d bytes (%d of them), %v", many, loadSeats, len(save), l.saves.Load(), took.Round(time.Second))
	t.Log("host to player: ", &l.down)
	t.Log("player to host: ", &l.up)
	t.Log("this program late by: ", &l.late)
	t.Logf("frames held back: %d of %d; links lost: %d; %.2f MB/s sent to the server", l.held.Load(), l.frames.Load(), l.dropped.Load(), float64(l.bytesSent.Load())/took.Seconds()/1e6)
	t.Logf("server: %.2f cores, held back by its limit %.1f s; its own memory at most %.0f MB; with files kept in memory %.0f MB after joining, %.0f MB at most; killed for memory %v times",
		used/float64(took.Microseconds()), waited/1e6, ownMost/(1<<20), joined/(1<<20), box.number("memory.peak", "")/(1<<20), box.number("memory.events", "oom_kill"))
	t.Log(lobby())
}
