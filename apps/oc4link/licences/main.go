// Writes the licences of everything oc4link is made of into one file, which has to go with it:
//
//	go run ./licences <file>
//
// (for the system in GOOS; run in apps/oc4link)
package main

import (
	"fmt"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strings"
)

func main() {
	if len(os.Args) != 2 {
		fmt.Fprintln(os.Stderr, "licences <file>")
		os.Exit(2)
	}
	if err := write(os.Args[1]); err != nil {
		fmt.Fprintln(os.Stderr, "licences:", err)
		os.Exit(1)
	}
}

func write(to string) error {
	list := exec.Command("go", "list", "-deps", "-f", `{{with .Module}}{{if not .Main}}{{.Path}} {{.Version}}{{"\t"}}{{.Dir}}{{end}}{{end}}`, ".")
	list.Stderr = os.Stderr
	out, err := list.Output()
	if err != nil {
		return err
	}
	folders := map[string]string{"Go " + runtime.Version(): filepath.Join(runtime.GOROOT(), "src", "..")}
	for _, line := range strings.Split(string(out), "\n") {
		if name, dir, ok := strings.Cut(strings.TrimSpace(line), "\t"); ok {
			folders[name] = dir
		}
	}
	names := make([]string, 0, len(folders))
	for name := range folders {
		names = append(names, name)
	}
	sort.Strings(names)
	text := "oc4link, the helper for playing with friends over Tailscale, is made with these.\n"
	wanted := regexp.MustCompile(`(?i)^(licen[sc]e|copying|notice|patents)(\.(md|txt))?$`)
	for _, name := range names {
		files, err := os.ReadDir(folders[name])
		if err != nil {
			return err
		}
		found := false
		for _, f := range files {
			if f.IsDir() || !wanted.MatchString(f.Name()) {
				continue
			}
			body, err := os.ReadFile(filepath.Join(folders[name], f.Name()))
			if err != nil {
				return err
			}
			found = true
			text += fmt.Sprintf("\n%s\n%s, %s\n\n%s\n", strings.Repeat("=", 78), name, f.Name(), strings.TrimSpace(strings.ReplaceAll(string(body), "\r\n", "\n")))
		}
		if !found {
			return fmt.Errorf("no licence in %s (%s)", name, folders[name])
		}
	}
	return os.WriteFile(to, []byte(text), 0o644)
}
