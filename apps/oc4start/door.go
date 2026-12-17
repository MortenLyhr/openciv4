package main

import (
	"bufio"
	"encoding/binary"
	"fmt"
	"io"
	"net"
	"os"
	"strings"
	"sync"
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
}

func (d *doorman) order(what, address string) string {
	if d.run == nil {
		if err := d.start(address); err != nil {
			say("the door: %v", err)
			return "no"
		}
	}
	fmt.Fprintln(d.orders, what+" "+address)
	select {
	case answer, ok := <-d.told:
		if ok {
			return answer
		}
	case <-time.After(10 * time.Second):
	}
	return "no"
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
func (d *doorman) host(port string) string {
	if d.port == port {
		return "yes"
	}
	answer := d.order("host", os.Getenv("OC4_START_LISTEN")+":"+port)
	if answer == "yes" {
		d.port = port
	}
	return answer
}

func (d *doorman) join(address string) string {
	if _, _, err := net.SplitHostPort(address); err != nil {
		address += ":2056"
	}
	return d.order("join", address)
}

func (d *doorman) end() {
	if d.run != nil {
		d.orders.Close()
		d.run.kill()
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
	host    bool
}

type player struct {
	conn net.Conn
	sent cutter // what the game says to it
}

// Follows one direction of a link, message by message.
type cutter struct {
	fromHost bool
	head     []byte
	left     uint32
}

// (the kinds of Net.cpp)
func mayPass(fromHost bool, kind byte, size uint32) bool {
	if fromHost {
		return size > 0 && size <= 256<<20 && (kind == 2 || kind == 4 || kind == 6 || kind == 7 || kind == 8)
	}
	return size > 0 && size <= 64<<10 && (kind == 1 || kind == 3 || kind == 5 || kind == 6)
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
			if !mayPass(c.fromHost, c.head[4], size) {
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

func (g *gate) opened(c net.Conn) {
	g.mu.Lock()
	if len(g.links) >= 64 {
		g.mu.Unlock()
		c.Close()
		return
	}
	g.next++
	id := g.next
	g.links[id] = &player{conn: c, sent: cutter{fromHost: g.host}}
	g.mu.Unlock()
	g.put(kOpened, id, nil)
	go func() {
		defer func() {
			c.Close()
			g.mu.Lock()
			delete(g.links, id)
			g.mu.Unlock()
			g.put(kClosed, id, nil)
		}()
		heard := cutter{fromHost: !g.host}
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

func door() int {
	files := handed(4)
	if files == nil {
		return 2
	}
	fromGame, toGame, orders, tell := files[0], files[1], files[2], files[3]
	g := &gate{out: toGame, links: map[uint32]*player{}}
	go func() {
		head := make([]byte, 9)
		for {
			if _, err := io.ReadFull(fromGame, head); err != nil {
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
		what, at, _ := strings.Cut(r.Text(), " ")
		switch what {
		case "host":
			l, err := net.Listen("tcp", at)
			if err != nil {
				say("door: %v", err)
				fmt.Fprintln(tell, "taken")
				continue
			}
			if listening != nil {
				listening.Close()
			}
			listening, g.host = l, true
			go func() {
				for {
					c, err := l.Accept()
					if err != nil {
						return
					}
					g.opened(c)
				}
			}()
			fmt.Fprintln(tell, "yes")
		case "join":
			g.mu.Lock()
			g.host = false
			g.tries++
			mine := g.tries
			g.mu.Unlock()
			current := func() bool {
				g.mu.Lock()
				defer g.mu.Unlock()
				return g.tries == mine
			}
			fmt.Fprintln(tell, "yes")
			go func() {
				// (the host may still be loading its game)
				for end := time.Now().Add(35 * time.Second); time.Now().Before(end) && current(); time.Sleep(time.Second) {
					if c, err := net.DialTimeout("tcp", at, 4*time.Second); err == nil {
						if !current() {
							c.Close()
							return
						}
						g.opened(c)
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
