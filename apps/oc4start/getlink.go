package main

import (
	"archive/zip"
	"errors"
	"io"
	"net/url"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"sync"
	"time"
)

// The Tailscale helper is not in the packages: who turns it on downloads it, from the release this program
// came with. The build writes here where it is and the checksums it must have (build.cmake); a build without
// them has the helper beside it, or none. The same helper serves a later OpenCiv4 that names the same one.
var (
	linkURL string // the zip
	linkZip string // its SHA-256
	linkSum string // and the program's in it
)

// (more than it has ever been; what is named by its checksum is not read on past it)
const mostLink = 200 << 20

type download struct {
	mu   sync.Mutex
	on   bool
	done bool   // (it was put there, this run)
	err  string // (why not; told once)
}

func linkName() string {
	if runtime.GOOS == "windows" {
		return "oc4link.exe"
	}
	return "oc4link"
}

// Where it is put: beside the helper's own folder, not in it, as the helper may write there.
func linkStore() string {
	if folder := linkFolder(); folder != "" {
		return folder + "-program"
	}
	return ""
}

func downloadedLink() string {
	if !sum64.MatchString(linkSum) || linkStore() == "" {
		return ""
	}
	return filepath.Join(linkStore(), linkSum[:16], linkName())
}

func canFetchLink() bool {
	return sum64.MatchString(linkZip) && downloadedLink() != "" && strings.HasPrefix(linkURL, "https://") && os.Getenv("OC4_LINK") == ""
}

// Tailscale can be had: the helper is here, or can be downloaded.
func mayHaveLink() bool { return linkFolder() != "" && (hasLink() || canFetchLink()) }

func linkSite() string {
	u, err := url.Parse(linkURL)
	if err != nil {
		return ""
	}
	if p := strings.Split(u.Path, "/"); u.Hostname() == "github.com" && len(p) > 2 {
		return "github.com/" + p[1] + "/" + p[2]
	}
	return u.Hostname()
}

// How the download stands; begun if need be. Empty: the helper is here.
func (g *download) state() (string, string) {
	g.mu.Lock()
	defer g.mu.Unlock()
	if g.on {
		return "download", ""
	}
	if g.err != "" {
		err := g.err
		g.err = ""
		return "error", err
	}
	if hasLink() {
		return "", ""
	}
	if !canFetchLink() {
		return "error", "the Tailscale helper is not there"
	}
	if g.done { // (not over and over)
		return "error", "the Tailscale helper was downloaded and is gone again: did a virus scanner take it?"
	}
	g.on = true
	go func() {
		err := fetchLink()
		g.mu.Lock()
		defer g.mu.Unlock()
		g.on, g.done = false, err == nil
		if err != nil {
			say("the Tailscale helper: %v", err)
			g.err = oneLine(err.Error())
		}
	}()
	return "download", ""
}

func fetchLink() error {
	store := linkStore()
	if err := os.MkdirAll(store, 0o700); err != nil {
		return err
	}
	shop, err := os.MkdirTemp(store, ".new-")
	if err != nil {
		return err
	}
	defer os.RemoveAll(shop)
	packed := filepath.Join(shop, "helper.zip")
	say("downloading %s", linkURL)
	if err := fetch(linkURL, packed, linkZip, false); err != nil {
		return err
	}
	files := filepath.Join(shop, "files")
	if err := openLink(packed, files); err != nil {
		return err
	}
	if sum, err := fileSum(filepath.Join(files, linkName())); err != nil || sum != linkSum {
		return errors.New("the download is not the helper OpenCiv4 was made with, and was thrown away")
	}
	target := filepath.Dir(downloadedLink())
	if sum, err := fileSum(downloadedLink()); err == nil && sum == linkSum {
		return nil // (another open OpenCiv4 was quicker)
	}
	os.RemoveAll(target) // (a broken one)
	if err := move(files, target); err != nil {
		return err
	}
	// (those of other versions; one still running stays on Windows)
	if old, err := os.ReadDir(store); err == nil {
		for _, e := range old {
			info, err := e.Info()
			if err != nil || strings.HasPrefix(e.Name(), ".new-") && time.Since(info.ModTime()) < 24*time.Hour {
				continue // (another one's download)
			}
			if p := filepath.Join(store, e.Name()); p != target {
				os.RemoveAll(p)
			}
		}
	}
	return nil
}

// The zip, whose checksum is known already: the program and its libraries' licences, nothing else of it.
func openLink(packed, to string) error {
	z, err := zip.OpenReader(packed)
	if err != nil {
		return err
	}
	defer z.Close()
	if err := os.Mkdir(to, 0o700); err != nil {
		return err
	}
	for _, name := range []string{linkName(), "oc4link-LICENSES.txt"} {
		in, err := z.Open(name)
		if err != nil {
			return err
		}
		out, err := os.OpenFile(filepath.Join(to, name), os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o700)
		if err == nil {
			_, err = io.Copy(out, io.LimitReader(in, mostLink))
			if e := out.Close(); err == nil {
				err = e
			}
		}
		in.Close()
		if err != nil {
			return err
		}
	}
	return nil
}

// Before it is started: still the one that was downloaded. (Else it is downloaded again.)
func stillLink(program string) {
	if program != downloadedLink() {
		return
	}
	if sum, err := fileSum(program); err != nil || sum != linkSum {
		say("the Tailscale helper has changed: downloaded again")
		os.RemoveAll(filepath.Dir(program))
	}
}
