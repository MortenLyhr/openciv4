//go:build !windows

package main

import (
	"os"
	"testing"
)

func TestCrashed(t *testing.T) {
	for how, want := range map[string]bool{"exit 0": false, "exit 1": false, "kill -SEGV $$": true, "kill -ABRT $$": true, "kill -TERM $$": false, "kill -KILL $$": false, "kill -INT $$": false} {
		c, err := launch(os.Environ(), nil, "", "/bin/sh", "-c", how)
		if err != nil {
			t.Fatal(err)
		}
		if code := c.wait(); crashed(code) != want {
			t.Errorf("%q ended with %d: crashed %v", how, code, !want)
		}
	}
}
