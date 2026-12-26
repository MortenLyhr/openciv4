package main

import (
	"bytes"
	"encoding/binary"
	"errors"
	"io"
	"sync"
	"time"
)

// The link to a game that has no network of its own: its standard input and output. Every player is a channel on it, as in
// apps/oc4core/Door.h: [kind][channel, 4 bytes][length, 4 bytes][data].

const (
	doorOpened = 3
	doorData   = 4
	doorClosed = 5
	doorOrder  = 7
	doorMost   = 64 << 10
	doorPiece  = 64               // (what each piece takes besides its bytes)
	doorWaits  = 16 << 20         // what may wait for a slow player, before the link to them ends (the whole game goes through it)
	doorSlow   = 10 * time.Second // a game that does not take what it is told for so long is ended: a thread of it does nothing else
)

type door struct {
	writing sync.Mutex
	out     io.WriteCloser
	kill    func()

	mu     sync.Mutex
	guests map[uint32]*guest
	next   uint32
	gone   bool
	over   chan struct{} // (all the game said is read)
}

func openDoor(out io.WriteCloser, in io.Reader, kill func()) *door {
	d := &door{out: out, kill: kill, guests: map[uint32]*guest{}, over: make(chan struct{})}
	go d.read(in)
	return d
}

func (d *door) put(kind byte, channel uint32, data []byte) error {
	b := make([]byte, 9, 9+len(data))
	b[0] = kind
	binary.LittleEndian.PutUint32(b[1:], channel)
	binary.LittleEndian.PutUint32(b[5:], uint32(len(data)))
	d.writing.Lock()
	defer d.writing.Unlock()
	defer time.AfterFunc(doorSlow, d.kill).Stop()
	_, err := d.out.Write(append(b, data...))
	return err
}

func (d *door) order(line string) { d.put(doorOrder, 0, []byte(line)) }

func (d *door) read(in io.Reader) {
	defer close(d.over)
	head := make([]byte, 9)
	for {
		if _, err := io.ReadFull(in, head); err != nil {
			break
		}
		size := binary.LittleEndian.Uint32(head[5:])
		if size > doorMost {
			break
		}
		data := make([]byte, size)
		if _, err := io.ReadFull(in, data); err != nil {
			break
		}
		d.mu.Lock()
		g := d.guests[binary.LittleEndian.Uint32(head[1:])]
		d.mu.Unlock()
		if g == nil {
			continue
		}
		switch head[0] {
		case doorData:
			g.take(data)
		case doorClosed:
			g.end()
		}
	}
	d.mu.Lock()
	d.gone = true
	all := d.guests
	d.guests = map[uint32]*guest{}
	d.mu.Unlock()
	for _, g := range all {
		g.end()
	}
	io.Copy(io.Discard, in)
}

func (d *door) connect() (io.ReadWriteCloser, error) {
	d.mu.Lock()
	if d.gone {
		d.mu.Unlock()
		return nil, errors.New("the game has ended")
	}
	d.next++
	g := &guest{door: d, id: d.next}
	g.changed.L = &g.mu
	d.guests[g.id] = g
	d.mu.Unlock()
	return g, d.put(doorOpened, g.id, []byte("player"))
}

type guest struct {
	door *door
	id   uint32

	mu      sync.Mutex
	changed sync.Cond
	waiting [][]byte
	size    int
	ended   bool
	once    sync.Once
}

func (g *guest) take(b []byte) {
	g.mu.Lock()
	defer g.mu.Unlock()
	if len(b) == 0 {
		return
	}
	if g.size += len(b) + doorPiece; g.size > doorWaits {
		g.ended, g.waiting = true, nil
	}
	if !g.ended {
		g.waiting = append(g.waiting, b)
	}
	g.changed.Broadcast()
}

func (g *guest) end() {
	g.mu.Lock()
	g.ended = true
	g.changed.Broadcast()
	g.mu.Unlock()
}

func (g *guest) Read(b []byte) (int, error) {
	g.mu.Lock()
	defer g.mu.Unlock()
	for len(g.waiting) == 0 {
		if g.ended {
			return 0, io.EOF
		}
		g.changed.Wait()
	}
	n := copy(b, g.waiting[0])
	if g.waiting[0] = g.waiting[0][n:]; len(g.waiting[0]) == 0 {
		g.waiting = g.waiting[1:]
		g.size -= doorPiece
	}
	g.size -= n
	return n, nil
}

func (g *guest) Write(b []byte) (int, error) {
	done := 0
	for part := range bytesOf(b, doorMost) {
		if err := g.door.put(doorData, g.id, part); err != nil {
			return done, err
		}
		done += len(part)
	}
	return done, nil
}

func (g *guest) Close() error {
	g.once.Do(func() {
		g.end()
		g.door.mu.Lock()
		delete(g.door.guests, g.id)
		g.door.mu.Unlock()
		g.door.put(doorClosed, g.id, nil)
	})
	return nil
}

func bytesOf(b []byte, most int) func(func([]byte) bool) {
	return func(yield func([]byte) bool) {
		for len(b) > 0 {
			n := min(len(b), most)
			if !yield(b[:n]) {
				return
			}
			b = b[n:]
		}
	}
}

// What a player's program may say to the game (the kinds of Net.cpp), message by message: [length, 4 bytes][kind]. Anything else
// ends the link before the game sees it. The seat (21) is the lobby's alone to say.
var playerSays = []byte{1, 3, 5, 6, 10, 12, 14, 15, 18, 19}

type cutter struct {
	head []byte
	left uint32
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
			if size == 0 || size > 64<<10 || bytes.IndexByte(playerSays, c.head[4]) < 0 {
				return false
			}
			c.left = size - 1
			c.head = c.head[:0]
		}
	}
	return true
}
