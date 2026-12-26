//go:build unix

package main

import (
	"os"
	"strconv"
	"syscall"
)

// The lobby goes before its games: when the processor is busy, and on Linux when the memory is full (a game goes on from its last turn).
func gentle(pid int) {
	syscall.Setpriority(syscall.PRIO_PROCESS, pid, 5)
	os.WriteFile("/proc/"+strconv.Itoa(pid)+"/oom_score_adj", []byte("800"), 0)
}
