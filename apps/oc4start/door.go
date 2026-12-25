package main

import (
	"bufio"
	"bytes"
	"encoding/binary"
	"fmt"
	"io"
	"net"
	"os"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"
)

// The door: the program that has the network. It hands the game one open link, and every other player is
// a channel on it (apps/oc4core/Door.h): [kind][channel, 4 bytes][length, 4 bytes][data]. Both ways only
// the game's own messages pass (Net.cpp: [length, 4 bytes][kind]...): a player who sends anything else is
// cut off before the game sees it, and a game taken over cannot speak to other programs of the network.
// Whom it reaches is told by the starter, over its own input, never by the game.

const (
	kOpened = 3
	kData   = 4
	kClosed = 5
	kFailed = 6
)
const most = 64 << 10

// The starter's side.
type doorman struct {
	in, out *os.File // the door's ends of the game's link
	run     *child
	orders  io.WriteCloser
	told    chan string
	port    string
	here    bool // (for friends on Tailscale: listening at this computer alone)
	orderNo int
}

func (d *doorman) order(what, address string, wait time.Duration) string {
	if d.run == nil {
		reaches := address
		if what == "link" || what == "friend" || d.here {
			reaches = linkControl()
		}
		if err := d.start(reaches); err != nil {
			say("the door: %v", err)
			return "no"
		}
	}
	// (numbered: an answer that came too late is not the next one's)
	d.orderNo++
	number := strconv.Itoa(d.orderNo)
	fmt.Fprintln(d.orders, number+" "+what+" "+address)
	for late := time.After(wait); ; {
		select {
		case line, ok := <-d.told:
			if !ok {
				return "no"
			}
			if n, answer, _ := strings.Cut(line, " "); n == number {
				return answer
			}
		case <-late:
			return "no"
		}
	}
}

func (d *doorman) start(address string) error {
	orderIn, orderOut, err := os.Pipe()
	if err != nil {
		return err
	}
	tellIn, tellOut, err := os.Pipe()
	if err != nil {
		return err
	}
	d.run, err = startDoor(address, []*os.File{d.in, d.out, orderIn, tellOut})
	orderIn.Close()
	tellOut.Close()
	if err != nil {
		return err
	}
	d.in.Close()
	d.out.Close()
	d.orders, d.told = orderOut, make(chan string, 1)
	go func() {
		defer close(d.told)
		for r := bufio.NewScanner(tellIn); r.Scan(); {
			d.told <- r.Text()
		}
	}()
	return nil
}

// (OC4_START_LISTEN: the address to listen at, for tests; else every one of this computer)
func (d *doorman) host(port string, here bool) string {
	if d.port == port && d.here == here {
		return "yes"
	}
	at := os.Getenv("OC4_START_LISTEN")
	if here {
		at = "127.0.0.1"
	}
	before := d.here
	d.here = here
	answer := d.order("host", at+":"+port, 10*time.Second)
	if answer == "yes" {
		d.port = port
	} else {
		d.here = before
	}
	return answer
}

func (d *doorman) join(address string) string {
	if _, _, err := net.SplitHostPort(address); err != nil {
		address += ":2056"
	}
	return d.order("join", address, 10*time.Second)
}

func (d *doorman) end() {
	if d.run != nil {
		d.orders.Close()
		ended := make(chan bool, 1)
		go func() { d.run.wait(); ended <- true }()
		select {
		case <-ended:
		case <-time.After(2 * time.Second): // (it closes the game to friends first)
			d.run.kill()
		}
	}
}

// The door's own side.
type gate struct {
	out     io.Writer
	writing sync.Mutex
	mu      sync.Mutex
	links   map[uint32]*player
	next    uint32
	tries   int // (the host being reached: a later one ends the search for the one before)
}

type player struct {
	conn net.Conn
	sent cutter // what the game says to it
}

// Which side of a link is the host's, told by the first message: a player says who it is (kind 1), a host
// tells the one before it to come (17). (A game can become the host of the others, and a player again.)
const (
	unknown = iota
	gameHosts
	gamePlays
)

// Follows one direction of a link, message by message.
type cutter struct {
	fromGame bool
	role     *atomic.Int32
	head     []byte
	left     uint32
}

// (the kinds of Net.cpp, by who says them: TestKinds looks that none is missing)
var hostSays = []byte{2, 4, 6, 7, 8, 9, 11, 13, 15, 16, 17, 18, 20}
var playerSays = []byte{1, 3, 5, 6, 10, 12, 14, 15, 18, 19}

func mayPass(fromHost bool, kind byte, size uint32) bool {
	if fromHost {
		return size > 0 && size <= 256<<20 && bytes.IndexByte(hostSays, kind) >= 0
	}
	return size > 0 && size <= 64<<10 && bytes.IndexByte(playerSays, kind) >= 0
}

func (c *cutter) pass(b []byte) bool {
	for len(b) > 0 {
		if c.left > 0 {
			n := min(uint32(len(b)), c.left)
			c.left -= n
			b = b[n:]
			continue
		}
		n := min(len(b), 5-len(c.head))
		c.head = append(c.head, b[:n]...)
		b = b[n:]
		if len(c.head) == 5 {
			size := binary.LittleEndian.Uint32(c.head)
			if kind := c.head[4]; kind == 1 || kind == 17 {
				is := int32(gamePlays)
				if c.fromGame == (kind == 17) {
					is = gameHosts
				}
				c.role.CompareAndSwap(unknown, is)
			}
			role := c.role.Load()
			if role == unknown || !mayPass(c.fromGame == (role == gameHosts), c.head[4], size) {
				return false
			}
			c.left = size - 1
			c.head = c.head[:0]
		}
	}
	return true
}

func (g *gate) put(kind byte, channel uint32, data []byte) error {
	b := make([]byte, 9, 9+len(data))
	b[0] = kind
	binary.LittleEndian.PutUint32(b[1:], channel)
	binary.LittleEndian.PutUint32(b[5:], uint32(len(data)))
	g.writing.Lock()
	defer g.writing.Unlock()
	_, err := g.out.Write(append(b, data...))
	return err
}

// (from: the address of one who came, "" for one the game had reached)
func (g *gate) opened(c net.Conn, from string) {
	g.mu.Lock()
	if len(g.links) >= 64 {
		g.mu.Unlock()
		c.Close()
		return
	}
	g.next++
	id := g.next
	role := new(atomic.Int32)
	g.links[id] = &player{conn: c, sent: cutter{fromGame: true, role: role}}
	g.mu.Unlock()
	g.put(kOpened, id, []byte(from))
	go func() {
		defer func() {
			c.Close()
			g.mu.Lock()
			delete(g.links, id)
			g.mu.Unlock()
			g.put(kClosed, id, nil)
		}()
		heard := cutter{role: role}
		buf := make([]byte, most)
		for {
			n, err := c.Read(buf)
			if n > 0 && !heard.pass(buf[:n]) {
				say("door: a player sent something that is not the game's: link ended")
				return
			}
			if n > 0 && g.put(kData, id, buf[:n]) != nil {
				return
			}
			if err != nil {
				return
			}
		}
	}()
}

func door(folder string) int {
	files := handed(4)
	if files == nil {
		return 2
	}
	fromGame, toGame, orders, tell := files[0], files[1], files[2], files[3]
	g := &gate{out: toGame, links: map[uint32]*player{}}
	friends := &helper{folder: folder}
	defer friends.unhost()
	go func() {
		head := make([]byte, 9)
		for {
			if _, err := io.ReadFull(fromGame, head); err != nil {
				friends.unhost()
				os.Exit(0) // (the game has ended)
			}
			id, size := binary.LittleEndian.Uint32(head[1:]), binary.LittleEndian.Uint32(head[5:])
			if size > most {
				os.Exit(1)
			}
			data := make([]byte, size)
			if _, err := io.ReadFull(fromGame, data); err != nil {
				os.Exit(0)
			}
			g.mu.Lock()
			p := g.links[id]
			g.mu.Unlock()
			if p == nil {
				continue
			}
			switch head[0] {
			case kData:
				if !p.sent.pass(data) {
					say("door: the game sent something that is not its own: link ended")
					p.conn.Close()
					continue
				}
				p.conn.SetWriteDeadline(time.Now().Add(20 * time.Second))
				if _, err := p.conn.Write(data); err != nil {
					p.conn.Close()
				}
			case kClosed:
				p.conn.Close()
			}
		}
	}()
	var listening net.Listener
	r := bufio.NewScanner(orders)
	for r.Scan() {
		number, order, _ := strings.Cut(r.Text(), " ")
		what, at, _ := strings.Cut(order, " ")
		answer := func(text string) { fmt.Fprintln(tell, number+" "+text) }
		switch what {
		case "link":
			answer(friends.order(at))
		case "host":
			l, err := net.Listen("tcp", at)
			if err != nil {
				say("door: %v", err)
				answer("taken")
				continue
			}
			if listening != nil {
				listening.Close()
			}
			listening = l
			go func() {
				for {
					c, err := l.Accept()
					if err != nil {
						return
					}
					from, _, err := net.SplitHostPort(c.RemoteAddr().String())
					if err != nil {
						from = "?"
					}
					g.opened(c, from)
				}
			}()
			answer("yes")
		case "join", "friend":
			g.mu.Lock()
			g.tries++
			mine := g.tries
			g.mu.Unlock()
			current := func() bool {
				g.mu.Lock()
				defer g.mu.Unlock()
				return g.tries == mine
			}
			answer("yes")
			reach := func() (net.Conn, error) { return net.DialTimeout("tcp", at, 4*time.Second) }
			if what == "friend" {
				reach = func() (net.Conn, error) { return friends.reach(at) }
			}
			go func() {
				// (the host may still be loading its game)
				for end := time.Now().Add(35 * time.Second); time.Now().Before(end) && current(); time.Sleep(time.Second) {
					if c, err := reach(); err == nil {
						if !current() {
							c.Close()
							return
						}
						g.opened(c, "")
						return
					}
				}
				if current() {
					g.put(kFailed, 0, nil)
				}
			}()
		}
	}
	return 0
}
