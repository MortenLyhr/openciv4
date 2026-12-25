package main

import (
	"archive/zip"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"os"
	"path"
	"path/filepath"
	"sort"
	"strings"
)

// What the player added to a mod or changed in it, brought over to the version that took its place. The mod
// is put in place as it came (install.go); the one before lies in Mods/.replaced. The first time the new one is
// started the player is asked, once, whether to keep the changes. To know them, what a mod was installed with
// is kept beside the notes (known.go), where no game can write: every file's checksum, and the text of the kinds
// that can be merged (merge.go).

type originals struct {
	sums map[string]string // by the file's place, in lower case
	text map[string][]byte
}

func originalsFile(mod string, before bool) string {
	sum := sha256.Sum256([]byte(mod))
	name := hex.EncodeToString(sum[:12])
	if before {
		name += ".before"
	}
	return filepath.Join(filepath.Dir(notesFile()), "mods-original", name+".zip")
}

// (without: the folders the mod saves settings in, where it was played already)
func keepOriginals(files, to string, without map[string]bool) error {
	if err := os.MkdirAll(filepath.Dir(to), 0o700); err != nil {
		return err
	}
	next := to + "." + nonce()
	f, err := os.OpenFile(next, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600)
	if err != nil {
		return err
	}
	defer os.Remove(next)
	z := zip.NewWriter(f)
	sums := map[string]string{}
	err = eachFile(files, without, func(rel, p string, size int64) error {
		sum, err := fileSum(p)
		if err != nil {
			return err
		}
		sums[strings.ToLower(rel)] = sum
		if !mergeable(rel) || size > mostText {
			return nil
		}
		text, err := os.ReadFile(p)
		if err != nil {
			return err
		}
		w, err := z.Create("text/" + strings.ToLower(rel))
		if err == nil {
			_, err = w.Write(text)
		}
		return err
	})
	if err == nil {
		var w io.Writer
		if w, err = z.Create("sums.json"); err == nil {
			err = json.NewEncoder(w).Encode(sums)
		}
	}
	if e := z.Close(); err == nil {
		err = e
	}
	if e := f.Close(); err == nil {
		err = e
	}
	if err != nil {
		return err
	}
	return os.Rename(next, to)
}

func readOriginals(from string) *originals {
	z, err := zip.OpenReader(from)
	if err != nil {
		return nil
	}
	defer z.Close()
	o := &originals{sums: map[string]string{}, text: map[string][]byte{}}
	for _, f := range z.File {
		r, err := f.Open()
		if err != nil {
			return nil
		}
		text, err := io.ReadAll(r)
		r.Close()
		if err != nil {
			return nil
		}
		if rel, ok := strings.CutPrefix(f.Name, "text/"); ok {
			o.text[rel] = text
		} else if json.Unmarshal(text, &o.sums) != nil {
			return nil
		}
	}
	if len(o.sums) == 0 {
		return nil
	}
	return o
}

func (o *originals) of(rel string) (sum string, text []byte) {
	if o == nil {
		return "", nil
	}
	return o.sums[strings.ToLower(rel)], o.text[strings.ToLower(rel)]
}

func eachFile(folder string, without map[string]bool, do func(rel, p string, size int64) error) error {
	return filepath.WalkDir(folder, func(p string, e os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		rel, err := filepath.Rel(folder, p)
		if err != nil {
			return err
		}
		rel = filepath.ToSlash(rel)
		if e.IsDir() {
			if _, out := without[rel]; out {
				return filepath.SkipDir
			}
			return nil
		}
		if !e.Type().IsRegular() || beside(rel) {
			return nil
		}
		info, err := e.Info()
		if err != nil {
			return err
		}
		return do(rel, p, info.Size())
	})
}

// Programs are never brought over, a game core least of all: the new version has the one that fits it.
func staysBehind(rel string) bool {
	switch strings.ToLower(path.Ext(rel)) {
	case ".dll", ".dylib", ".so", ".exe", ".com", ".bat", ".cmd", ".ps1", ".vbs", ".sh", ".command", ".lnk", ".pyd", ".pyc", ".pyo", ".mark":
		return true
	}
	return false
}

type change struct {
	rel  string
	text []byte // what is put there; nil: the player's file as it is
	new  bool   // the new version has none of that name
}

type changes struct {
	bring  []change
	notes  []string // what could not be, and values both had changed
	unsure bool     // the mod's own files of before are not known: some of these may be left from it
}

func asideOf(mod string) string {
	return filepath.Join(filepath.Dir(mod), ".replaced", filepath.Base(mod))
}

// The player's changes in the mod that this one took the place of.
func changesFor(mod string, may map[string]bool) (changes, error) {
	var out changes
	before := asideOf(mod)
	if info, err := os.Lstat(before); err != nil || !info.IsDir() {
		return out, nil
	}
	was := readOriginals(originalsFile(mod, true))
	out.unsure = was == nil
	now := map[string]string{}
	if err := eachFile(mod, may, func(rel, p string, _ int64) error {
		now[strings.ToLower(rel)] = p
		return nil
	}); err != nil {
		return out, err
	}
	err := eachFile(before, may, func(rel, p string, size int64) error {
		if staysBehind(rel) {
			return nil
		}
		mine, err := fileSum(p)
		if err != nil {
			return err
		}
		old, base := was.of(rel)
		if mine == old {
			return nil
		}
		there, ok := now[strings.ToLower(rel)]
		if !ok {
			if old != "" {
				out.notes = append(out.notes, rel+": you had changed it, and the new version has no such file any more")
				return nil
			}
			out.bring = append(out.bring, change{rel: rel, new: true})
			return nil
		}
		its, err := fileSum(there)
		if err != nil {
			return err
		}
		if its == mine {
			return nil
		}
		if old != "" && its == old {
			out.bring = append(out.bring, change{rel: rel})
			return nil
		}
		if mergeable(rel) && size <= mostText {
			a, err := os.ReadFile(p)
			if err != nil {
				return err
			}
			b, err := os.ReadFile(there)
			if err != nil {
				return err
			}
			if text, clashes, ok := merge(rel, base, a, b); ok {
				for _, c := range clashes {
					out.notes = append(out.notes, rel+": yours is kept, "+c)
				}
				if string(text) != string(b) {
					out.bring = append(out.bring, change{rel: rel, text: text})
				}
				return nil
			}
		}
		if old == "" { // (it may just as well be the old version's own)
			out.notes = append(out.notes, rel+": it is not the same as before. If you had changed it, do that again")
		} else {
			out.notes = append(out.notes, rel+": you and the new version both changed it, and the new version's is used")
		}
		return nil
	})
	return out, err
}

func (c changes) text(name string) string {
	added, changed := 0, 0
	var names []string
	for _, b := range c.bring {
		if b.new {
			added++
		} else {
			changed++
		}
		names = append(names, path.Base(b.rel))
	}
	count := func(n int, what string) string {
		if n == 1 {
			return "1 file " + what
		}
		return fmt.Sprintf("%d files %s", n, what)
	}
	var both []string
	if added > 0 {
		both = append(both, count(added, "added"))
	}
	if changed > 0 {
		both = append(both, count(changed, "changed"))
	}
	text := name + " is a newly installed copy. The one before it had changes of your own, " + strings.Join(both, " and ") + ":\n\n" + some(names, 8, ", ")
	if c.unsure {
		text += "\n\nOpenCiv4 does not know which files came with the old copy, so some of these may be left over from it."
	}
	text += "\n\nPut them into the new one? They are files that change the mod: only say yes if you know them."
	return text + "\n\nIf not, they stay in Mods/.replaced until the mod is installed again."
}

func some(list []string, most int, between string) string {
	var out []string
	for i, s := range list {
		if i == most {
			return strings.Join(out, between) + between + fmt.Sprintf("and %d more", len(list)-most)
		}
		out = append(out, clean(s))
	}
	return strings.Join(out, between)
}

const keepThem, leaveThem = "Keep them", "Leave them out"

// The mod is about to be played, and the player knows its files: what is still open about the one before.
func (s *starter) settle(mod string) {
	r, ok := records()[mod]
	if !ok {
		return
	}
	if !r.Changes && len(r.Notes) == 0 {
		// (installed before OpenCiv4 kept this, and not changed since)
		if _, err := os.Lstat(originalsFile(mod, false)); errors.Is(err, os.ErrNotExist) && r.From != "" {
			if err := keepOriginals(mod, originalsFile(mod, false), r.May); err != nil {
				say("what %s was installed with is not kept: %v", mod, err)
			}
		}
		return
	}
	notes := r.Notes
	if r.Changes {
		if s.questions >= mostQuestions {
			return // (another time)
		}
		c, err := changesFor(mod, r.May)
		if err != nil {
			say("the changes in the %s before are not known: %v", mod, err)
		} else if len(c.bring) == 0 {
			notes = append(notes, c.notes...)
		} else if s.askAnewWith("changes "+mod, c.text(modName(mod)), keepThem, leaveThem) {
			if err := bring(mod, c.bring); err != nil {
				say("bringing over to %s: %v", mod, err)
				tell("Your changes could not all be put into " + modName(mod) + ".\n\n" + clean(err.Error()))
			}
			notes = append(notes, c.notes...)
			if r.Files, err = fingerprint(mod, r.May, false); err != nil {
				say("%s: %v", mod, err)
				return
			}
		}
	}
	r.Changes, r.Notes = false, nil
	if err := keepRecord(mod, r); err != nil {
		say("the answer is not kept: %v", err)
	}
	if len(notes) > 0 {
		for _, n := range notes {
			say("%s: %s", modName(mod), clean(n))
		}
		tell("About your changes in " + modName(mod) + ":\n\n" + some(notes, 6, "\n") + "\n\nThe whole list is in OpenCiv4's log. Your old files are in Mods/.replaced.")
	}
}

func bring(mod string, list []change) error {
	from, err := os.OpenRoot(asideOf(mod))
	if err != nil {
		return err
	}
	defer from.Close()
	to, err := os.OpenRoot(mod) // (no link in it leads elsewhere)
	if err != nil {
		return err
	}
	defer to.Close()
	for _, c := range list {
		rel := sameFolders(mod, c.rel)
		for i := range rel {
			if rel[i] == '/' {
				if err := to.Mkdir(filepath.FromSlash(rel[:i]), 0o755); err != nil && !errors.Is(err, os.ErrExist) {
					return err
				}
			}
		}
		if err := putFile(from, to, c, rel); err != nil {
			return fmt.Errorf("%s: %w", c.rel, err)
		}
	}
	return ownRights(mod)
}

func putFile(from, to *os.Root, c change, rel string) error {
	out, err := to.OpenFile(filepath.FromSlash(rel), os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0o644)
	if err != nil {
		return err
	}
	if c.text != nil {
		_, err = out.Write(c.text)
	} else if in, _ := plainFile(from, filepath.FromSlash(c.rel)); in == nil {
		err = errors.New("it is not there any more")
	} else {
		_, err = io.Copy(out, in)
		in.Close()
	}
	if e := out.Close(); err == nil {
		err = e
	}
	return err
}

// The place as the mod there writes it (Assets/python or Assets/Python: two folders on Linux).
func sameFolders(mod, rel string) string {
	parts, at := strings.Split(rel, "/"), mod
	for i, part := range parts {
		list, _ := os.ReadDir(at)
		sort.Slice(list, func(a, b int) bool { return list[a].Name() == part && list[b].Name() != part })
		for _, e := range list {
			if strings.EqualFold(e.Name(), part) {
				parts[i] = e.Name()
				break
			}
		}
		at = filepath.Join(at, parts[i])
	}
	return strings.Join(parts, "/")
}
