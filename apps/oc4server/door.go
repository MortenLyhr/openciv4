package main

import (
	"bytes"
	"encoding/binary"
)

// The pieces of a player's link (room.go), as in apps/oc4core/Door.h: [kind][channel, 4 bytes][length, 4 bytes][data].
const (
	kindOpened = 3
	kindData   = 4
	kindClosed = 5
	kindOrder  = 7
	kindSwitch = 8 // the rest of this channel goes directly (WebRTC)
	pieceMost  = 64 << 10
	pieceCosts = 64       // (what each takes besides its bytes)
	waitsMost  = 24 << 20 // what may wait for a slow player, before the link to them ends (the whole game goes through it)
	waitsFair  = 1 << 20  // what of a player's may wait for the host
	waitsAll   = 200 << 20
	turnMost   = 16 << 20 // a save a host sends
)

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
var playerSays = []byte{1, 3, 5, 6, 10, 12, 14, 15, 18, 19, 22}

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
