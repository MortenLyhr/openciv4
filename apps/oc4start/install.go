package main

import (
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"regexp"
	"runtime"
	"slices"
	"strconv"
	"strings"
	"time"
)

// Installing a mod. A game cannot: it has no network and the mods' folder is read only for it. The zip is
// fetched here (https only, and it must have the checksum OpenCiv4's list names) or picked by the player,
// and opened by this program again as "unpack" (unpack.go), locked in with nothing but an empty folder.
// What comes out is looked through, gets its fingerprint and is put in place.

// A mod on OpenCiv4's list (apps/oc4core/mods.ini, as the game reads it: main.cpp, --where).
type listed struct {
	section, id, name, version, url, sha256 string
	strip                                   int
	target, writes                          string // (writes: the folder it saves its settings in)
	parts, ini                              []string
	core                                    string // (its game core's mark and version: src/mods/ModMark.h)
	art                                     bool   // pictures laid over any game (kind = art), not a mod
	part                                    bool   // only a download of another's (kind = part), not offered by itself
}

var sum64 = regexp.MustCompile(`^[0-9a-f]{64}$`)

func parseListed(line string) (listed, bool) {
	f := strings.Split(line, "\t")
	if len(f) != 13 {
		return listed{}, false
	}
	several := func(s string) []string {
		if s == "" {
			return nil
		}
		return strings.Split(s, "\x1f")
	}
	e := listed{section: f[0], id: f[1], name: f[2], version: f[3], url: f[4], sha256: f[5], target: f[7], writes: f[8], parts: several(f[9]), ini: several(f[10]), core: f[11], art: f[12] == "art", part: f[12] == "part"}
	e.strip, _ = strconv.Atoi(f[6])
	if e.name == "" {
		e.name = e.section
	}
	return e, folderName(e.target) && (e.writes == "" || folderName(e.writes)) && (len(e.parts) > 0 || sum64.MatchString(e.sha256) && strings.HasPrefix(e.url, "https://"))
}

func (e listed) label() string { return strings.TrimSpace(e.name + " " + e.version) }

// The downloads a mod of the list is made of, in order.
func (s *starter) downloads(e listed) []listed {
	if len(e.parts) == 0 {
		return []listed{e}
	}
	var out []listed
	for _, id := range e.parts {
		for _, p := range s.list {
			if p.id == id && len(p.parts) == 0 {
				out = append(out, p)
				break
			}
		}
	}
	if len(out) != len(e.parts) {
		return nil
	}
	return out
}

// What tells one release of it from another: the checksums of its downloads (its version may stay the same).
func (s *starter) sums(e listed) string {
	var out []string
	for _, d := range s.downloads(e) {
		out = append(out, d.sha256)
	}
	return strings.Join(out, " ")
}

func (s *starter) sites(e listed) string {
	var out []string
	for _, d := range s.downloads(e) {
		if u, err := url.Parse(d.url); err == nil {
			site := strings.TrimPrefix(u.Hostname(), "www.")
			if site == "github.com" { // (whose there)
				if p := strings.Split(u.Path, "/"); len(p) > 2 {
					site += "/" + p[1] + "/" + p[2]
				}
			}
			if !slices.Contains(out, site) {
				out = append(out, site)
			}
		}
	}
	return strings.Join(out, ", ")
}

// A plain folder name, on every system.
func folderName(s string) bool {
	if s == "" || len(s) > 100 || s != clean(s) || strings.ContainsAny(s, `/\:*?"<>|`) || s[0] == '.' || s[0] == ' ' || strings.HasSuffix(s, ".") || strings.HasSuffix(s, " ") {
		return false
	}
	base, _, _ := strings.Cut(strings.ToUpper(s), ".")
	switch strings.TrimSpace(base) {
	case "CON", "PRN", "AUX", "NUL":
		return false
	}
	return !regexp.MustCompile(`^(COM|LPT)[0-9]$`).MatchString(strings.TrimSpace(base))
}

const mostDownload = 2 << 30

var web = &http.Client{
	Timeout: 30 * time.Minute,
	CheckRedirect: func(r *http.Request, via []*http.Request) error {
		if r.URL.Scheme != "https" || len(via) > 10 {
			return errors.New("the site sends elsewhere, and not by https")
		}
		return nil
	},
}

func fetch(from, to, sum string) error {
	r, err := http.NewRequest("GET", from, nil)
	if err != nil || r.URL.Scheme != "https" {
		return errors.New("not an https address")
	}
	r.Header.Set("User-Agent", "OpenCiv4")
	answer, err := web.Do(r)
	if err != nil {
		return errors.New("the download failed: is there a connection?")
	}
	defer answer.Body.Close()
	if answer.StatusCode != 200 {
		return fmt.Errorf("the download failed (%s)", answer.Status)
	}
	f, err := os.OpenFile(to, os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o600)
	if err != nil {
		return err
	}
	h := sha256.New()
	_, err = io.Copy(io.MultiWriter(f, h), io.LimitReader(answer.Body, mostDownload))
	if e := f.Close(); err == nil {
		err = e
	}
	if err != nil {
		return errors.New("the download broke off")
	}
	if got := hex.EncodeToString(h.Sum(nil)); got != sum {
		say("%s: SHA-256 %s, the list has %s", from, got, sum)
		return errors.New("the download is not the file OpenCiv4's list names, and was thrown away")
	}
	return nil
}

// An empty folder of its own for one install, in the mods' (so that what it makes is put in place whole).
func (s *starter) workshop() (string, error) {
	mods := filepath.Join(s.own(), "Mods")
	if old, err := filepath.Glob(filepath.Join(mods, ".installing-*")); err == nil { // (broken off ones)
		for _, p := range old {
			if info, err := os.Lstat(p); err == nil && time.Since(info.ModTime()) > 24*time.Hour {
				os.RemoveAll(p)
			}
		}
	}
	shop := filepath.Join(mods, ".installing-"+nonce())
	return shop, os.MkdirAll(filepath.Join(shop, "files"), 0o755)
}

func (s *starter) install(section string) string {
	for _, e := range s.list {
		if e.section == section && !e.part {
			return s.installListed(e, "")
		}
	}
	return "no That mod is not on OpenCiv4's list."
}

// A mod of the list, downloaded, or from a zip that has its checksum.
func (s *starter) installListed(e listed, zip string) string {
	parts := s.downloads(e)
	if parts == nil {
		return "no " + e.label() + ": a part of it is not on the list for this computer."
	}
	target := filepath.Join(s.own(), "Mods", e.target)
	if target == s.mod {
		return "no " + e.name + " is loaded now. Start OpenCiv4 without it first."
	}
	text := "Download " + e.label() + " from " + s.sites(e) + " and install it?\n\nIt is used only if it is exactly the file on OpenCiv4's list."
	from := s.sites(e)
	if zip != "" {
		text = "Install " + e.label() + " from this file?\n\n" + clean(filepath.Base(zip)) + "\n\nIt is exactly the file on OpenCiv4's list."
	}
	if e.art {
		text += "\n\nIt changes only how the game looks: you turn its parts on in the game's options."
	}
	if e.writes != "" {
		text += "\n\nThe mod may then save its settings in its own folder " + e.writes + "."
	}
	text += replaces(target)
	if !s.askAnew("install "+e.section, text) {
		return "no Not installed."
	}
	shop, err := s.workshop()
	defer os.RemoveAll(shop)
	if err != nil {
		return "no " + clean(err.Error())
	}
	files := filepath.Join(shop, "files")
	for i, p := range parts {
		archive := zip
		if zip == "" {
			archive = filepath.Join(shop, strconv.Itoa(i)+".zip")
			say("downloading %s", p.url)
			if err := fetch(p.url, archive, p.sha256); err != nil {
				return "no " + p.label() + ": " + clean(err.Error()) + "."
			}
		}
		if _, err := unzip(archive, files, strconv.Itoa(p.strip), p.sha256); err != nil {
			return "no " + p.label() + ": " + clean(err.Error()) + "."
		}
		if err := markCore(files, p.core); err != nil {
			return "no " + p.label() + ": " + clean(err.Error()) + "."
		}
	}
	if len(e.ini) > 0 {
		if f, err := os.OpenFile(filepath.Join(files, e.target+".ini"), os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o644); err == nil {
			fmt.Fprintf(f, "[CONFIG]\n%s\n", strings.Join(e.ini, "\n"))
			f.Close()
		}
	}
	r := record{Name: e.name, Version: e.version, Zips: s.sums(e), From: from, Listed: true, Art: e.art, Since: today(), May: map[string]bool{}}
	if e.writes != "" {
		if _, ok := grantableIn(files, filepath.Join(files, e.writes)); ok {
			r.May[e.writes] = true
		}
	}
	if err := s.putInPlace(files, target, r); err != nil {
		return "no " + e.label() + ": " + clean(err.Error()) + "."
	}
	if e.art {
		return "yes " + e.label() + " is installed. Close OpenCiv4 and start it again: the game's Options then have a tab for it."
	}
	return "yes " + e.label() + " is installed."
}

// The folder of the art pack of the list that is installed, with the files it was installed with, or "".
func (s *starter) artPack() string {
	for _, e := range s.list {
		if !e.art {
			continue
		}
		folder := filepath.Join(real(filepath.Join(s.own(), "Mods")), e.target)
		if _, err := os.Lstat(folder); err != nil {
			continue
		}
		if state, r := look(folder); state == modUnchanged && r.Listed && r.Art {
			return folder
		}
		say("%s is not used: its files are not the ones that were installed", folder)
	}
	return ""
}

// The mark of a mod's game core beside it, for multiplayer (src/mods/ModMark.h), from the list: the zip had the
// checksum the list names, so its core is the one the list speaks of. Not over a mark the mod brings itself.
func markCore(files, core string) error {
	mark, version, ok := strings.Cut(core, " ")
	library := coreIn(files)
	if !ok || library == "" {
		return nil
	}
	sum, err := fileSum(filepath.Join(files, "Assets", library))
	if err != nil {
		return err
	}
	f, err := os.OpenFile(filepath.Join(files, "Assets", "CvGameCoreDLL.mark"), os.O_CREATE|os.O_EXCL|os.O_WRONLY, 0o644)
	if errors.Is(err, os.ErrExist) {
		return nil
	}
	if err != nil {
		return err
	}
	_, err = fmt.Fprintf(f, "core = %s\nversion = %s\nfile = %s\n", mark, version, sum)
	if e := f.Close(); err == nil {
		err = e
	}
	return err
}

func replaces(target string) string {
	if _, err := os.Lstat(target); err != nil {
		return ""
	}
	return "\n\nIt takes the place of the one there is. Your settings stay, and the old files are kept in Mods/.replaced. If you changed or added other files, OpenCiv4 asks about them when you start the mod."
}

// A zip the player picks: one of the list's, by its checksum, or a mod of the player's own.
func (s *starter) installZip() string {
	if s.questions >= mostQuestions {
		return "no Start OpenCiv4 again to install more mods."
	}
	s.questions++
	zip := pickZip()
	if zip == "" {
		return "no No file was chosen."
	}
	sum, err := fileSum(zip)
	if err != nil {
		return "no That file cannot be read."
	}
	for _, e := range s.list {
		if len(e.parts) == 0 && e.sha256 == sum {
			if e.part {
				return "no That is one part of " + e.name + ". Install " + e.name + " from the list: it brings them all."
			}
			return s.installListed(e, zip)
		}
	}
	label := clean(filepath.Base(zip))
	shop, err := s.workshop()
	defer os.RemoveAll(shop)
	if err != nil {
		return "no " + clean(err.Error())
	}
	files := filepath.Join(shop, "files")
	name, err := unzip(zip, files, "find", sum)
	if err != nil {
		return "no " + label + ": " + clean(err.Error()) + "."
	}
	if name == "" { // (Assets at its top: named as the file)
		name = strings.TrimSuffix(filepath.Base(zip), filepath.Ext(zip))
	}
	if !folderName(name) {
		return "no " + label + ": no folder can be named " + clean(name) + "."
	}
	if info, err := os.Lstat(filepath.Join(files, "Assets")); err != nil || !info.IsDir() {
		return "no " + label + " is not a mod: it has no Assets folder at its top."
	}
	target := filepath.Join(s.own(), "Mods", name)
	if target == s.mod {
		return "no " + name + " is loaded now. Start OpenCiv4 without it first."
	}
	text := "OpenCiv4 does not know this mod:\n\n" + name + "\nfrom " + label + "\n\nIt plays locked in: it cannot reach your other files or the network."
	if hasCore(files) {
		text += "\n\nIt has a game core of its own, which is a program and not only scripts."
	}
	if only32BitCore(files) {
		text += "\n\nIt will probably not work: " + wrongCore
	}
	if !s.askAnew("installzip "+sum, text+replaces(target)+"\n\nInstall it and allow it to play?") {
		return "no Not installed."
	}
	if err := s.putInPlace(files, target, record{Name: name, From: label, Since: today(), May: map[string]bool{}}); err != nil {
		return "no " + name + ": " + clean(err.Error()) + "."
	}
	return "yes " + name + " is installed."
}

// The unpacked files become the mod: looked through, with the settings of the one before, which is kept aside.
func (s *starter) putInPlace(files, target string, r record) error {
	inside := "Assets"
	if r.Art {
		inside = "CustomAssets"
	}
	if info, err := os.Lstat(filepath.Join(files, inside)); err != nil || !info.IsDir() {
		return errors.New("it has no " + inside + " folder")
	}
	// (strict: nothing but files and folders came out of the box)
	if _, err := fingerprint(files, nil, true); err != nil {
		return err
	}
	home := filepath.Join(real(filepath.Dir(target)), filepath.Base(target)) // (as real(target), once it is there)
	state, old := look(home)
	// What it comes with, before the player's settings go into it.
	original, before := originalsFile(home, false), originalsFile(home, true)
	fresh := original + ".next"
	defer os.Remove(fresh)
	if err := keepOriginals(files, fresh, nil); err != nil {
		return err
	}
	was := readOriginals(original)
	if was == nil && r.Zips != "" && r.Zips == old.Zips {
		was = readOriginals(fresh) // (the same release once more)
	}
	keep := s.still(target, old.May)
	for folder := range r.May {
		if f, ok := grantableIn(real(target), filepath.Join(target, folder)); ok && f == filepath.Join(real(target), folder) {
			keep[folder] = true
		}
	}
	for folder := range keep {
		if _, ok := r.May[folder]; !ok && r.Listed {
			continue
		}
		clashes, err := copySettings(target, files, folder, was)
		if err != nil {
			return err
		}
		r.Notes = append(r.Notes, clashes...)
	}
	files1, err := fingerprint(files, r.May, true)
	if err != nil {
		return err
	}
	r.Files = files1
	aside := asideOf(target)
	there := false
	// (the player's changes are still in the one before that, never asked about: that one stays aside)
	still := old.Changes && state == modUnchanged
	if _, err := os.Lstat(target); err == nil {
		there = true
		if still {
			aside = filepath.Join(filepath.Dir(files), "before")
		}
		if err := os.MkdirAll(filepath.Dir(aside), 0o755); err != nil {
			return err
		}
		if old.Changes && !still { // (changed again before it was asked about: neither is thrown away)
			move(aside, aside+" "+today()+" "+nonce()[:6])
		}
		if err := os.RemoveAll(aside); err != nil {
			return err
		}
		if err := move(target, aside); err != nil {
			return errors.New("the one there is cannot be moved: is another OpenCiv4 playing it?")
		}
	}
	err = move(files, target)
	if err == nil {
		if err = ownRights(target); err == nil {
			if there && !r.Art {
				if !still {
					os.Remove(before)
					if _, e := os.Lstat(original); e == nil {
						os.Rename(original, before)
					} else if was != nil {
						keepCopy(fresh, before)
					}
				}
				c, e := changesFor(home, r.May)
				if e != nil {
					say("the changes in the %s before are not known: %v", home, e)
				}
				r.Changes = len(c.bring) > 0
				if !r.Changes {
					r.Notes = append(r.Notes, c.notes...)
				}
			} else {
				r.Notes = nil
			}
			if len(r.Notes) > mostNotes {
				r.Notes = r.Notes[:mostNotes]
			}
			if e := os.Rename(fresh, original); e != nil {
				say("what %s was installed with is not kept: %v", home, e)
				os.Remove(original)
			}
			err = keepRecord(home, r)
		}
		if err != nil {
			os.RemoveAll(target)
		}
	}
	if err != nil && there {
		move(aside, target)
	}
	return err
}

const mostNotes = 200

func keepCopy(from, to string) {
	if b, err := os.ReadFile(from); err == nil {
		os.WriteFile(to, b, 0o600)
	}
}

// The player's settings over the new mod's: value by value where that can be, so that what the new version
// brings is there too, and whole files otherwise.
func copySettings(target, files, folder string, was *originals) (notes []string, err error) {
	from, to := filepath.Join(target, filepath.FromSlash(folder)), filepath.Join(files, filepath.FromSlash(folder))
	if _, err := os.Lstat(from); err != nil {
		return nil, nil
	}
	err = filepath.WalkDir(from, func(p string, e os.DirEntry, err error) error {
		if err != nil {
			return err
		}
		rel, err := filepath.Rel(from, p)
		if err != nil {
			return err
		}
		if e.IsDir() {
			return os.MkdirAll(filepath.Join(to, rel), 0o755)
		}
		if !e.Type().IsRegular() {
			return fmt.Errorf("%s is not an ordinary file", rel)
		}
		if info, err := e.Info(); err == nil && info.Size() <= mostText && isSettings(rel) {
			if next, err := os.ReadFile(filepath.Join(to, rel)); err == nil {
				mine, err := os.ReadFile(p)
				if err != nil {
					return err
				}
				place := folder + "/" + filepath.ToSlash(rel)
				_, base := was.of(place)
				if text, clashes, ok := merge(rel, base, mine, next); ok {
					for _, c := range clashes {
						notes = append(notes, place+": yours is kept, "+c)
					}
					return os.WriteFile(filepath.Join(to, rel), text, 0o644)
				}
			}
		}
		in, err := os.Open(p)
		if err != nil {
			return err
		}
		defer in.Close()
		out, err := os.OpenFile(filepath.Join(to, rel), os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0o644)
		if err != nil {
			return err
		}
		_, err = io.Copy(out, in)
		if e := out.Close(); err == nil {
			err = e
		}
		return err
	})
	return notes, err
}

// (Windows refuses while a virus scanner reads the new files)
func move(from, to string) error {
	err := os.Rename(from, to)
	for i := 0; err != nil && runtime.GOOS == "windows" && i < 20; i++ {
		time.Sleep(250 * time.Millisecond)
		err = os.Rename(from, to)
	}
	return err
}
