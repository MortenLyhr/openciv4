package main

import (
	"archive/zip"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strconv"
	"strings"
)

// oc4start unpack <folder> <strip>: opens a mod's zip, which may be made to do harm, locked in: it is handed
// the open file, may write in that one folder, and has no network. It answers with a line: "ok", and the
// name of the mod's folder in the zip if it was to find it ("find"), or "no" and why.

const (
	mostFiles    = 200_000
	mostUnpacked = 16 << 30
)

func unpack(folder, strip string) int {
	files := handed(2)
	if files == nil {
		return 2
	}
	name, err := unpackInto(files[0], folder, strip)
	if err != nil {
		fmt.Fprintf(files[1], "no\t%s\n", clean(err.Error()))
		return 1
	}
	fmt.Fprintf(files[1], "ok\t%s\n", clean(name))
	return 0
}

// The starter's side.
func unzip(archive, folder, strip, sum string) (string, error) {
	f, err := os.Open(archive)
	if err != nil {
		return "", err
	}
	defer f.Close()
	// (the file that is open now is the one with the checksum)
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil || hex.EncodeToString(h.Sum(nil)) != sum {
		return "", errors.New("the file changed meanwhile")
	}
	in, out, err := os.Pipe()
	if err != nil {
		return "", err
	}
	defer in.Close()
	c, err := startUnpack(folder, strip, []*os.File{f, out})
	out.Close()
	if err != nil {
		return "", err
	}
	said, _ := io.ReadAll(io.LimitReader(in, 4096))
	in.Close()
	code := c.wait()
	answer, text, _ := strings.Cut(strings.TrimRight(string(said), "\n"), "\t")
	if answer == "no" && text != "" {
		return "", errors.New(clean(text))
	}
	if answer != "ok" || code != 0 {
		return "", errors.New("it could not be unpacked")
	}
	return clean(text), nil
}

func unpackInto(file *os.File, folder, strip string) (string, error) {
	info, err := file.Stat()
	if err != nil {
		return "", err
	}
	archive, err := zip.NewReader(file, info.Size())
	if err != nil {
		return "", errors.New("it is not a zip file")
	}
	if len(archive.File) > mostFiles {
		return "", errors.New("too many files")
	}
	n, name := 0, ""
	if strip == "find" {
		if n, name, err = modIn(archive); err != nil {
			return "", err
		}
	} else if n, err = strconv.Atoi(strip); err != nil {
		return "", err
	}
	left := int64(mostUnpacked)
	for _, z := range archive.File {
		rel, err := placeOf(z.Name, n)
		if err != nil {
			return "", err
		}
		if rel == "" {
			continue
		}
		to := filepath.Join(folder, filepath.FromSlash(rel))
		if strings.HasSuffix(plainSlashes(z.Name), "/") {
			if err := os.MkdirAll(to, 0o755); err != nil {
				return "", err
			}
			continue
		}
		if !z.Mode().IsRegular() {
			return "", fmt.Errorf("%s is a link, not a file", rel)
		}
		if err := os.MkdirAll(filepath.Dir(to), 0o755); err != nil {
			return "", err
		}
		if err := one(z, to, &left); err != nil {
			return "", fmt.Errorf("%s: %w", rel, err)
		}
	}
	return name, nil
}

func one(z *zip.File, to string, left *int64) error {
	in, err := z.Open()
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.OpenFile(to, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0o644)
	if err != nil {
		return errors.New("cannot be written")
	}
	n, err := io.Copy(out, io.LimitReader(in, *left+1))
	if e := out.Close(); err == nil {
		err = e
	}
	if *left -= n; err == nil && *left < 0 {
		err = errors.New("too much to unpack")
	}
	return err
}

func plainSlashes(name string) string { return strings.ReplaceAll(name, `\`, "/") }

// Where a file of the zip goes, without the first folders of its name; "": nowhere, it has no more than those.
func placeOf(name string, strip int) (string, error) {
	name = plainSlashes(name)
	bad := fmt.Errorf("unsafe name in the zip: %s", name)
	if strings.HasPrefix(name, "/") || strings.ContainsAny(name, ":\x00") {
		return "", bad
	}
	var parts []string
	for _, p := range strings.Split(name, "/") {
		if p == "" || p == "." {
			continue
		}
		if p == ".." || strings.HasSuffix(p, ".") || strings.HasSuffix(p, " ") || p != strings.Map(func(r rune) rune {
			if r < 32 {
				return -1
			}
			return r
		}, p) {
			return "", bad
		}
		parts = append(parts, p)
	}
	if len(parts) <= strip {
		return "", nil
	}
	return strings.Join(parts[strip:], "/"), nil
}

// Where the mod is in a zip: at the top (Assets there), or in the one folder at the top.
func modIn(archive *zip.Reader) (int, string, error) {
	only, one, inside := "", true, false
	for _, z := range archive.File {
		name := plainSlashes(z.Name)
		first, rest, deep := strings.Cut(name, "/")
		if first == "__MACOSX" || !deep && beside(name) { // (what a Mac adds)
			continue
		}
		if first == "Assets" && rest != "" {
			return 0, "", nil
		}
		if !deep || only != "" && only != first {
			one = false
		}
		if only == "" {
			only = first
		}
		inside = inside || strings.HasPrefix(rest, "Assets/")
	}
	if one && inside {
		return 1, only, nil
	}
	return 0, "", errors.New("it is not a mod: there is no Assets folder at its top")
}
