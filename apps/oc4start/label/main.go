// Writes what Windows shows as a Go program's details (its name, maker and version) as a .syso, which go build
// takes in when it lies beside the program's sources:
//
//	go run ./label <out.syso> <program> <description> <version>
//
// (Microsoft's rc and cvtres make such a file too, but Go's linker does not read theirs: "sectnum < 0".)
// The formats are Microsoft's published ones: "PE Format" (COFF object, .rsrc section) and VS_VERSIONINFO.
package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"os"
	"regexp"
	"strconv"
	"unicode/utf16"
)

func wide(s string) []byte {
	var b bytes.Buffer
	binary.Write(&b, binary.LittleEndian, append(utf16.Encode([]rune(s)), 0))
	return b.Bytes()
}

func pad(b []byte) []byte {
	for len(b)%4 != 0 {
		b = append(b, 0)
	}
	return b
}

// A block: its length, its value's, whether that is text, its name, the value, the blocks in it.
func block(name string, text bool, value []byte, inside ...[]byte) []byte {
	size, kind := len(value), uint16(0)
	if text {
		size, kind = size/2, 1
	}
	b := pad(append(make([]byte, 6), wide(name)...))
	b = append(b, value...)
	for _, in := range inside {
		b = append(pad(b), in...)
	}
	binary.LittleEndian.PutUint16(b[0:], uint16(len(b)))
	binary.LittleEndian.PutUint16(b[2:], uint16(size))
	binary.LittleEndian.PutUint16(b[4:], kind)
	return b
}

func label(program, description, version string) []byte {
	var n [4]uint32
	for i, text := range regexp.MustCompile(`[0-9]+`).FindAllString(version, 4) {
		v, _ := strconv.ParseUint(text, 10, 16)
		n[i] = uint32(v)
	}
	var fixed bytes.Buffer
	high, low := n[0]<<16|n[1], n[2]<<16|n[3]
	binary.Write(&fixed, binary.LittleEndian, []uint32{0xFEEF04BD, 0x10000, high, low, high, low, 0x3F, 0, 0x40004, 1, 0, 0, 0})
	var texts [][]byte
	for _, t := range [][2]string{{"CompanyName", "The openciv4 contributors"}, {"FileDescription", description}, {"FileVersion", version},
		{"InternalName", program}, {"LegalCopyright", "MIT License, github.com/bssth/openciv4"}, {"OriginalFilename", program + ".exe"},
		{"ProductName", "OpenCiv4"}, {"ProductVersion", version}} {
		texts = append(texts, block(t[0], true, wide(t[1])))
	}
	return block("VS_VERSION_INFO", false, fixed.Bytes(),
		block("StringFileInfo", true, nil, block("040904B0", true, nil, texts...)),
		block("VarFileInfo", true, nil, block("Translation", false, []byte{0x09, 0x04, 0xB0, 0x04})))
}

// The object file: a header, one section, one relocation (the resource's address), one symbol (the section).
func object(data []byte) []byte {
	const entry, header, section = 3 * 24, 20, 40 // (where the data's entry is: after three directories of one)
	le := binary.LittleEndian
	var r bytes.Buffer
	for level, id := range []uint32{16, 1, 0x409} { // (its type, VERSION; its name; its language)
		binary.Write(&r, le, []uint16{0, 0, 0, 0, 0, 0, 0, 1})
		next := uint32((level + 1) * 24)
		if level < 2 {
			next |= 1 << 31
		}
		binary.Write(&r, le, []uint32{id, next})
	}
	binary.Write(&r, le, []uint32{entry + 16, uint32(len(data)), 0, 0})
	r.Write(pad(data))
	raw := r.Bytes()

	var o bytes.Buffer
	relocation := uint32(header + section + len(raw))
	binary.Write(&o, le, []uint16{0x8664, 1})
	binary.Write(&o, le, []uint32{0, relocation + 10, 1})
	binary.Write(&o, le, []uint16{0, 0})
	o.WriteString(".rsrc\x00\x00\x00")
	binary.Write(&o, le, []uint32{0, 0, uint32(len(raw)), header + section, relocation, 0})
	binary.Write(&o, le, []uint16{1, 0})
	binary.Write(&o, le, uint32(0x40000040)) // (data, to be read)
	o.Write(raw)
	binary.Write(&o, le, []uint32{entry, 0})
	binary.Write(&o, le, uint16(3)) // (IMAGE_REL_AMD64_ADDR32NB)
	o.WriteString(".rsrc\x00\x00\x00")
	binary.Write(&o, le, uint32(0))
	binary.Write(&o, le, []uint16{1, 0})
	o.Write([]byte{3, 0})           // (a static symbol, nothing more about it)
	binary.Write(&o, le, uint32(4)) // (no table of long names)
	return o.Bytes()
}

func main() {
	if len(os.Args) != 5 {
		fmt.Fprintln(os.Stderr, "label <out.syso> <program> <description> <version>")
		os.Exit(2)
	}
	if err := os.WriteFile(os.Args[1], object(label(os.Args[2], os.Args[3], os.Args[4])), 0o644); err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
