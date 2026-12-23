package main

import (
	"os"
	"syscall"
	"unsafe"
)

var messageBox = syscall.NewLazyDLL("user32.dll").NewProc("MessageBoxW")

func box(text string, flags uintptr) uintptr {
	t, _ := syscall.UTF16PtrFromString(text)
	c, _ := syscall.UTF16PtrFromString("OpenCiv4")
	r, _, _ := messageBox.Call(0, uintptr(unsafe.Pointer(t)), uintptr(unsafe.Pointer(c)), flags)
	return r
}

// The player's yes or no, in a window of the system's: above the game, "No" the button that is ready.
// (its buttons are always Yes and No, so the text ends in a question)
// (OC4_START_ANSWER=yes|no answers for tests: it is this program's environment, which the game cannot change.)
func question(text, _, _ string) bool {
	if a := os.Getenv("OC4_START_ANSWER"); a != "" {
		return a == "yes"
	}
	const yesNo, warning, second, foreground, topmost = 4, 0x30, 0x100, 0x10000, 0x40000
	return box(text, yesNo|warning|second|foreground|topmost) == 6
}

func tell(text string) {
	if os.Getenv("OC4_START_ANSWER") == "" {
		box(text, 0x10|0x10000)
	}
}
