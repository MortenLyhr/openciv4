package main

import (
	"fmt"
	"io"
	"os"
	"path/filepath"
)

// For an update of the server (tools/server/release.sh): the list of accounts and games, server.db, is copied aside while no server runs,
// and can be put back if the new server is no good, also when that one has already changed the file to its own form. The saves are files
// of their own and need no copy: a server only ever adds to them. Both are done by the server's own program, because its image has no
// shell and the data are its user's alone.
const keptData = "before-update"

func keepData(data string, back bool) error {
	from, to := filepath.Join(data, "server.db"), filepath.Join(data, keptData, "server.db")
	if back {
		from, to = to, from
	}
	in, err := os.Open(from)
	if err != nil {
		if !back && os.IsNotExist(err) { // (a server that has never run: nothing to keep)
			return os.RemoveAll(filepath.Join(data, keptData))
		}
		return err
	}
	defer in.Close()
	if err := os.MkdirAll(filepath.Dir(to), 0o700); err != nil {
		return err
	}
	out, err := os.OpenFile(to+".new", os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o600)
	if err != nil {
		return err
	}
	if _, err = io.Copy(out, in); err == nil {
		err = out.Sync()
	}
	if e := out.Close(); err == nil {
		err = e
	}
	if err != nil {
		os.Remove(to + ".new")
		return err
	}
	if back { // (what a server that was stopped in the middle of a change left beside the file belongs to the file that goes)
		os.Remove(to + "-journal")
		os.Remove(to + "-wal")
		os.Remove(to + "-shm")
	}
	if err := os.Rename(to+".new", to); err != nil {
		return err
	}
	at, _ := os.Stat(to)
	fmt.Printf("%d bytes\n", at.Size())
	return nil
}
