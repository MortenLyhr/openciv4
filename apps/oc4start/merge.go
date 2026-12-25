package main

import (
	"bytes"
	"encoding/json"
	"encoding/xml"
	"io"
	"path"
	"strings"
	"unicode/utf8"
)

// A file the player changed, and the new version of its mod changed too: what the mod was installed with
// (base, nil when that is not known), the player's (mine) and the new version's (next) become one. Of a value
// both changed the player's stays, and is named in clashes. ok is false where that cannot be done surely.
func merge(name string, base, mine, next []byte) (out []byte, clashes []string, ok bool) {
	for _, b := range [][]byte{base, mine, next} {
		if len(b) > mostText || bytes.IndexByte(b, 0) >= 0 {
			return nil, nil, false
		}
	}
	switch strings.ToLower(path.Ext(name)) {
	case ".ini", ".cfg":
		return mergeIni(base, mine, next)
	case ".json":
		return mergeJSON(base, mine, next)
	case ".xml", ".txt":
		if out, ok = mergeLines(base, mine, next); ok && strings.EqualFold(path.Ext(name), ".xml") && wellFormed(next) && !wellFormed(out) {
			ok = false
		}
		return out, nil, ok
	}
	return nil, nil, false // (a script whose lines fit together need not work)
}

const mostText = 8 << 20

// The kinds merge can do something with.
func mergeable(name string) bool {
	switch strings.ToLower(path.Ext(name)) {
	case ".ini", ".cfg", ".json", ".xml", ".txt":
		return true
	}
	return false
}

// ... value by value: what a mod may write its settings in again as it likes (BUG keeps one of its lists in a .txt
// that only it can read).
func isSettings(name string) bool {
	switch strings.ToLower(path.Ext(name)) {
	case ".ini", ".cfg", ".json":
		return true
	}
	return false
}

// Whether the player's value is taken over the new version's, and whether both had changed it.
func choose(base string, known bool, mine, next string) (take, clash bool) {
	if mine == next || known && mine == base {
		return false, false
	}
	return true, known && next != base
}

// --- .ini: [section], key = value, comments with ; or #.

type iniLine struct {
	section, key string // (lower case; key "" for all but a value)
	head, value  string // the line up to its value, and that
}

type iniFile struct {
	lines []iniLine
	at    map[string]int // section + "\n" + key: its line
	end   map[string]int // the last line of a section with anything in it
	names map[string]string
	eol   string
}

func parseIni(text []byte) (*iniFile, bool) {
	f := &iniFile{at: map[string]int{}, end: map[string]int{}, names: map[string]string{}, eol: lineEnd(text)}
	section := ""
	f.end[""] = -1
	for i, line := range splitLines(text) {
		plain := strings.TrimSpace(strings.TrimPrefix(line, "\ufeff"))
		l := iniLine{section: section, head: line}
		switch {
		case plain == "":
		case plain[0] == ';' || plain[0] == '#':
			f.end[section] = i
		case plain[0] == '[':
			to := strings.IndexByte(plain, ']')
			if to < 0 {
				return nil, false
			}
			section = strings.ToLower(strings.TrimSpace(plain[1:to]))
			if _, twice := f.end[section]; twice {
				return nil, false
			}
			l.section, f.end[section], f.names[section] = section, i, line
		default:
			name, value, there := strings.Cut(line, "=")
			key := strings.ToLower(strings.TrimSpace(strings.TrimPrefix(name, "\ufeff")))
			id := section + "\n" + key
			if _, twice := f.at[id]; !there || key == "" || twice || strings.Contains(value, `"""`) || strings.Contains(value, "'''") {
				return nil, false
			}
			bare := strings.TrimLeft(value, " \t")
			l.key, l.head, l.value = key, line[:len(line)-len(bare)], strings.TrimRight(bare, " \t")
			f.at[id], f.end[section] = i, i
		}
		f.lines = append(f.lines, l)
	}
	return f, true
}

func (f *iniFile) get(id string) (string, bool) {
	if f == nil {
		return "", false
	}
	i, ok := f.at[id]
	if !ok {
		return "", false
	}
	return f.lines[i].value, true
}

func mergeIni(base, mine, next []byte) ([]byte, []string, bool) {
	var b *iniFile
	if base != nil {
		b, _ = parseIni(base) // (nil when it cannot be read: as not known)
	}
	m, ok1 := parseIni(mine)
	n, ok2 := parseIni(next)
	if !ok1 || !ok2 {
		return nil, nil, false
	}
	var clashes []string
	more := map[string][]string{} // what goes at the end of a section
	var sections []string         // ... of which the new version has none
	changed := false
	for _, l := range m.lines {
		if l.key == "" {
			continue
		}
		id := l.section + "\n" + l.key
		was, known := b.get(id)
		if i, there := n.at[id]; there {
			to := &n.lines[i]
			take, clash := choose(was, known, l.value, to.value)
			if clash {
				clashes = append(clashes, strings.TrimSpace(strings.TrimRight(strings.TrimSpace(to.head), "="))+" = "+l.value+" (the new version: "+to.value+")")
			}
			if take {
				to.value, changed = l.value, true
			}
		} else if !known { // (one the player's file alone has; one the new version took out stays out)
			if _, there := n.end[l.section]; !there && len(more[l.section]) == 0 {
				sections = append(sections, l.section)
			}
			more[l.section] = append(more[l.section], l.head+l.value)
			changed = true
		}
	}
	if !changed {
		return next, clashes, true
	}
	last := map[int]string{}
	for section, i := range n.end {
		if len(more[section]) > 0 {
			last[i] = section
		}
	}
	var out []string
	if len(more[""]) > 0 && n.end[""] < 0 {
		out = append(out, more[""]...)
	}
	for i, l := range n.lines {
		out = append(out, l.head+l.value)
		if section, ok := last[i]; ok {
			out = append(out, more[section]...)
		}
	}
	for _, section := range sections {
		if section != "" {
			if len(out) > 0 && strings.TrimSpace(out[len(out)-1]) != "" {
				out = append(out, "")
			}
			out = append(append(out, m.names[section]), more[section]...)
		}
	}
	return joinLines(out, n.eol, true), clashes, true
}

// --- .json: values by their names, one inside the other; a list is one value.

type jsonObject struct {
	keys   []string
	values map[string]json.RawMessage
}

func parseObject(text []byte) (*jsonObject, bool) {
	d := json.NewDecoder(bytes.NewReader(text))
	if t, err := d.Token(); err != nil || t != json.Delim('{') {
		return nil, false
	}
	o := &jsonObject{values: map[string]json.RawMessage{}}
	for d.More() {
		t, err := d.Token()
		key, ok := t.(string)
		if _, twice := o.values[key]; err != nil || !ok || twice {
			return nil, false
		}
		var v json.RawMessage
		if d.Decode(&v) != nil {
			return nil, false
		}
		o.keys, o.values[key] = append(o.keys, key), v
	}
	_, err := d.Token()
	return o, err == nil
}

func compact(v json.RawMessage) string {
	var b bytes.Buffer
	if json.Compact(&b, v) != nil {
		return string(v)
	}
	return b.String()
}

func mergeJSON(base, mine, next []byte) ([]byte, []string, bool) {
	if !json.Valid(mine) || !json.Valid(next) || !utf8.Valid(mine) || !utf8.Valid(next) {
		return nil, nil, false
	}
	if base != nil && !json.Valid(base) {
		base = nil
	}
	if _, ok := parseObject(next); !ok {
		return nil, nil, false
	}
	var clashes []string
	out, ok := mergeObjects(base, mine, next, "", &clashes, 0)
	if !ok {
		return nil, nil, false
	}
	if compact(out) == compact(next) {
		return next, clashes, true
	}
	indent := "\t"
	for _, line := range splitLines(next) {
		if in := line[:len(line)-len(strings.TrimLeft(line, " \t"))]; in != "" {
			indent = in
			break
		}
	}
	var pretty bytes.Buffer
	if json.Indent(&pretty, out, "", indent) != nil {
		return nil, nil, false
	}
	return joinLines(splitLines(pretty.Bytes()), lineEnd(next), true), clashes, true
}

func mergeObjects(base, mine, next json.RawMessage, where string, clashes *[]string, deep int) (json.RawMessage, bool) {
	m, ok1 := parseObject(mine)
	n, ok2 := parseObject(next)
	if !ok1 || !ok2 || deep > 100 {
		return nil, false
	}
	b, ok := parseObject(base)
	if !ok {
		b = &jsonObject{}
	}
	for _, key := range m.keys {
		my := m.values[key]
		was, known := b.values[key]
		its, there := n.values[key]
		if !there {
			if !known {
				n.keys, n.values[key] = append(n.keys, key), my
			}
			continue
		}
		if both, ok := mergeObjects(was, my, its, where+key+".", clashes, deep+1); ok {
			n.values[key] = both
			continue
		}
		take, clash := choose(compact(was), known, compact(my), compact(its))
		if clash {
			*clashes = append(*clashes, where+key+" = "+compact(my)+" (the new version: "+compact(its)+")")
		}
		if take {
			n.values[key] = my
		}
	}
	var out bytes.Buffer
	out.WriteByte('{')
	for i, key := range n.keys {
		if i > 0 {
			out.WriteByte(',')
		}
		e := json.NewEncoder(&out)
		e.SetEscapeHTML(false)
		if e.Encode(key) != nil {
			return nil, false
		}
		out.WriteByte(':')
		out.Write(n.values[key])
	}
	out.WriteByte('}')
	return out.Bytes(), true
}

// --- Other text: line by line, as far as the two did not change the same place.

func splitLines(text []byte) []string {
	s := strings.TrimSuffix(strings.ReplaceAll(string(text), "\r\n", "\n"), "\n")
	if s == "" {
		return nil
	}
	return strings.Split(s, "\n")
}

func lineEnd(text []byte) string {
	if bytes.Contains(text, []byte("\r\n")) {
		return "\r\n"
	}
	return "\n"
}

func joinLines(lines []string, eol string, last bool) []byte {
	s := strings.Join(lines, eol)
	if last && len(lines) > 0 {
		s += eol
	}
	return []byte(s)
}

func mergeLines(base, mine, next []byte) ([]byte, bool) {
	m, n := splitLines(mine), splitLines(next)
	whole := func(lines []string) []byte {
		return joinLines(lines, lineEnd(next), bytes.HasSuffix(next, []byte("\n")))
	}
	if base == nil {
		// (what it was is not known: the player's, when it is the new version's with lines put in)
		i := 0
		for _, line := range m {
			if i < len(n) && line == n[i] {
				i++
			}
		}
		return whole(m), i == len(n) && i > 0
	}
	b := splitLines(base)
	inMine, ok1 := matches(b, m)
	inNext, ok2 := matches(b, n)
	if !ok1 || !ok2 {
		return nil, false
	}
	var out []string
	for i, j, k := 0, 0, 0; i < len(b) || j < len(m) || k < len(n); {
		// (the next line of the old one that both still have)
		i2 := i
		for i2 < len(b) && (inMine[i2] < 0 || inNext[i2] < 0) {
			i2++
		}
		j2, k2 := len(m), len(n)
		if i2 < len(b) {
			j2, k2 = inMine[i2], inNext[i2]
		}
		was, my, its := b[i:i2], m[j:j2], n[k:k2]
		switch {
		case equal(my, was), equal(my, its):
			out = append(out, its...)
		case equal(its, was):
			out = append(out, my...)
		default:
			return nil, false
		}
		if i2 < len(b) {
			out = append(out, n[k2])
			i2, j2, k2 = i2+1, j2+1, k2+1
		}
		i, j, k = i2, j2, k2
	}
	return whole(out), true
}

func equal(a, b []string) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if a[i] != b[i] {
			return false
		}
	}
	return true
}

// For each line of a, the line of b it is, or -1: the shortest way from one to the other (Myers' algorithm).
// Not for texts that have little to do with each other.
func matches(a, b []string) ([]int, bool) {
	at := make([]int, len(a))
	for i := range at {
		at[i] = -1
	}
	from := 0
	for from < len(a) && from < len(b) && a[from] == b[from] {
		at[from] = from
		from++
	}
	ae, be := len(a), len(b)
	for ae > from && be > from && a[ae-1] == b[be-1] {
		ae--
		be--
		at[ae] = be
	}
	x0, y0 := a[from:ae], b[from:be]
	n, m := len(x0), len(y0)
	const most = 800
	far := map[int]int{1: 0}
	var trace []map[int]int
	for d := 0; d <= n+m; d++ {
		if d > most {
			return nil, false
		}
		was := make(map[int]int, d+2)
		for k := -d - 1; k <= d+1; k++ {
			if v, ok := far[k]; ok {
				was[k] = v
			}
		}
		trace = append(trace, was)
		for k := -d; k <= d; k += 2 {
			x := 0
			if k == -d || k != d && far[k-1] < far[k+1] {
				x = far[k+1]
			} else {
				x = far[k-1] + 1
			}
			y := x - k
			for x < n && y < m && x0[x] == y0[y] {
				x, y = x+1, y+1
			}
			far[k] = x
			if x >= n && y >= m {
				for x, y = n, m; d >= 0; d-- {
					v, k := trace[d], x-y
					before := k - 1
					if k == -d || k != d && v[k-1] < v[k+1] {
						before = k + 1
					}
					px := v[before]
					py := px - before
					for x > px && y > py && x > 0 && y > 0 {
						x, y = x-1, y-1
						at[from+x] = from + y
					}
					x, y = px, py
				}
				return at, true
			}
		}
	}
	return at, true
}

func wellFormed(text []byte) bool {
	d := xml.NewDecoder(bytes.NewReader(text))
	d.CharsetReader = func(_ string, in io.Reader) (io.Reader, error) { return in, nil }
	for {
		if _, err := d.Token(); err == io.EOF {
			return true
		} else if err != nil {
			// (a character of an old code page is no fault here)
			return strings.Contains(err.Error(), "invalid UTF-8")
		}
	}
}
