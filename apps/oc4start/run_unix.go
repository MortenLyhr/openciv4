//go:build !windows

package main

import (
	"os"
	"os/exec"
	"strconv"
	"syscall"
)

// A program this one started.
type child struct{ cmd *exec.Cmd }

func (c *child) wait() int {
	c.cmd.Wait()
	if how, ok := c.cmd.ProcessState.Sys().(syscall.WaitStatus); ok && how.Signaled() {
		return 128 + int(how.Signal()) // (as a shell has it)
	}
	return c.cmd.ProcessState.ExitCode()
}

// (a window of its own it would have only on Windows)
func quiet(cmd *exec.Cmd) {}

// Whether a program that ended so had a fault; not when it was closed or stopped.
func crashed(code int) bool {
	switch syscall.Signal(code - 128) {
	case syscall.SIGSEGV, syscall.SIGBUS, syscall.SIGILL, syscall.SIGFPE, syscall.SIGABRT, syscall.SIGTRAP:
		return true
	}
	return false
}

func (c *child) kill() { c.cmd.Process.Signal(syscall.SIGKILL) }

// The files handed to a program are its numbers 3, 4, ...
func launch(env []string, files []*os.File, folder string, line ...string) (*child, error) {
	cmd := exec.Command(line[0], line[1:]...)
	cmd.Stdout, cmd.Stderr, cmd.ExtraFiles, cmd.Env, cmd.Dir = os.Stdout, os.Stderr, files, env, folder
	if err := cmd.Start(); err != nil {
		return nil, err
	}
	return &child{cmd}, nil
}

func handed(n int) []*os.File {
	var files []*os.File
	for i := 0; i < n; i++ {
		syscall.CloseOnExec(3 + i)
		files = append(files, os.NewFile(uintptr(3+i), "handed"+strconv.Itoa(i)))
	}
	return files
}

// A program that goes on when this one ends: another open OpenCiv4 may be using it.
func launchApart(line ...string) error {
	cmd := exec.Command(line[0], line[1:]...)
	cmd.Env, cmd.Dir, cmd.SysProcAttr = environment(), "/", &syscall.SysProcAttr{Setsid: true}
	if err := cmd.Start(); err != nil {
		return err
	}
	go cmd.Wait()
	return nil
}
