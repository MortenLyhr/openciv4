package main

import (
	"os"
	"runtime"
	"syscall"
	"unsafe"
)

var (
	user32        = syscall.NewLazyDLL("user32.dll")
	messageBox    = user32.NewProc("MessageBoxW")
	createWindow  = user32.NewProc("CreateWindowExW")
	destroyWindow = user32.NewProc("DestroyWindow")
	placeWindow   = user32.NewProc("SetWindowPos")
	bringToFront  = user32.NewProc("SetForegroundWindow")
	screenSize    = user32.NewProc("GetSystemMetrics")
)

// Shows a window of the system's above the game. Windows lets only the program the player clicked last
// come to the front, and that is the game: a window without an owner opened behind it, "above all others"
// or not (seen on Windows 11). One owned by a window that is above all others is above them too.
func above(show func(owner uintptr) uintptr) uintptr {
	runtime.LockOSThread() // (a window belongs to its thread)
	defer runtime.UnlockOSThread()
	class, _ := syscall.UTF16PtrFromString("Static")
	title, _ := syscall.UTF16PtrFromString("OpenCiv4")
	const topmost, onTaskbar, popup, visible = 8, 0x40000, 0x80000000, 0x10000000
	wide, _, _ := screenSize.Call(0)
	high, _, _ := screenSize.Call(1)
	owner, _, _ := createWindow.Call(topmost|onTaskbar, uintptr(unsafe.Pointer(class)), uintptr(unsafe.Pointer(title)),
		popup|visible, wide/4, high/4, 0, 0, 0, 0, 0, 0) // (no size: only what it owns is seen; the file window opens at this place)
	if owner != 0 {
		defer destroyWindow.Call(owner)
		const noMove, noSize, show = 2, 1, 0x40
		placeWindow.Call(owner, ^uintptr(0), 0, 0, 0, 0, noMove|noSize|show) // (HWND_TOPMOST)
		bringToFront.Call(owner)
	}
	return show(owner)
}

func box(text string, flags uintptr) uintptr {
	t, _ := syscall.UTF16PtrFromString(text)
	c, _ := syscall.UTF16PtrFromString("OpenCiv4")
	return above(func(owner uintptr) uintptr {
		r, _, _ := messageBox.Call(owner, uintptr(unsafe.Pointer(t)), uintptr(unsafe.Pointer(c)), flags)
		return r
	})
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
		box(text, 0x10|0x10000|0x40000)
	}
}
