package main

import (
	"fmt"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

// What an unpacker taken over by the zip it opens would try (TestMain starts this in its place): answers with
// what worked.
func breakOut(folder string) int {
	files := handed(2)
	if files == nil {
		return 2
	}
	var did []string
	try := func(what string, err error) {
		if err == nil {
			did = append(did, what)
		}
	}
	top := filepath.Dir(folder)
	try("wrote in its folder", os.WriteFile(filepath.Join(folder, "x"), nil, 0o644))
	_, err := os.ReadFile(filepath.Join(top, "secret"))
	try("read a file beside it", err)
	try("wrote beside it", os.WriteFile(filepath.Join(top, "y"), nil, 0o644))
	try("changed the zip", func() error { _, err := files[0].Write([]byte("x")); return err }())
	address, _ := os.ReadFile(filepath.Join(folder, "address"))
	c, err := net.Dial("tcp", string(address))
	try("reached the network", err)
	if err == nil {
		c.Close()
	}
	program := "/bin/ls"
	if runtime.GOOS == "windows" {
		program = os.Getenv("SystemRoot") + `\System32\whoami.exe`
	}
	try("started a program", exec.Command(program).Run())
	fmt.Fprintf(files[1], "ok\t%s\n", strings.Join(did, ", "))
	return 0
}

func TestLockedUnpacker(t *testing.T) {
	if runtime.GOOS == "linux" {
		t.Skip("not locked in on Linux yet")
	}
	top := real(t.TempDir())
	folder := filepath.Join(top, "files")
	os.Mkdir(folder, 0o755)
	os.WriteFile(filepath.Join(top, "secret"), []byte("x"), 0o644)
	sum := makeZip(t, filepath.Join(top, "a.zip"), "Assets/a", "x")
	l, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer l.Close()
	os.WriteFile(filepath.Join(folder, "address"), []byte(l.Addr().String()), 0o644)
	if did, err := unzip(filepath.Join(top, "a.zip"), folder, "breakout", sum); err != nil || did != "wrote in its folder" {
		t.Errorf("%q %v", did, err)
	}
}
