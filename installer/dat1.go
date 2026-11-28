package main

// Fallout 1's DAT archive (MASTER.DAT, CRITTER.DAT). Layout, from
// knowledge/references/game-anatomy/formats-fallout.md:
//
//	header      u32 dirs, u32, u32 0, u32           (all big-endian)
//	dir names   u8 length + name, "." is the root
//	per dir     u32 files, u32, u32 16, u32, then per file:
//	            u8 length + name, u32 attr (0x20 stored, 0x40 LZSS),
//	            u32 offset, u32 unpacked size, u32 packed size
//
// An LZSS member is a run of blocks headed by a signed big-endian i16 N:
// N > 0 is N bytes of LZSS, N < 0 is -N stored bytes, N = 0 ends it. Every
// LZSS block starts with a fresh 4 KiB ring of spaces written from 4078.
// The last stored block can claim more bytes than the member has, so reading
// stops at the unpacked size from the directory.

import (
	"bufio"
	"encoding/binary"
	"errors"
	"fmt"
	"io"
	"os"
	"strings"
)

type datEntry struct {
	Attr, Offset, Size, Packed uint32
}

type Dat1 struct {
	f       *os.File
	size    int64
	entries map[string]datEntry // key: upper case, backslash separated
}

const (
	datStored = 0x20
	datPacked = 0x40
)

func datKey(p string) string {
	return strings.ToUpper(strings.ReplaceAll(p, "/", `\`))
}

func OpenDat1(path string) (*Dat1, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	d, err := readDat1(f)
	if err != nil {
		f.Close()
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	return d, nil
}

func readDat1(f *os.File) (*Dat1, error) {
	st, err := f.Stat()
	if err != nil {
		return nil, err
	}
	d := &Dat1{f: f, size: st.Size(), entries: map[string]datEntry{}}
	r := bufio.NewReader(f)
	var hdr [4]uint32
	if err := binary.Read(r, binary.BigEndian, &hdr); err != nil {
		return nil, errNotDat1
	}
	// 65 directories in the real MASTER.DAT; a few thousand would already be absurd.
	if hdr[0] == 0 || hdr[0] > 10000 || hdr[2] != 0 {
		return nil, errNotDat1
	}
	dirs := make([]string, hdr[0])
	for i := range dirs {
		if dirs[i], err = readName(r); err != nil {
			return nil, errNotDat1
		}
	}
	if dirs[0] != "." {
		return nil, errNotDat1
	}
	for _, dir := range dirs {
		var dh [4]uint32
		if err := binary.Read(r, binary.BigEndian, &dh); err != nil {
			return nil, errNotDat1
		}
		if dh[2] != 16 || int64(dh[0])*17 > d.size {
			return nil, errNotDat1
		}
		for j := uint32(0); j < dh[0]; j++ {
			name, err := readName(r)
			if err != nil {
				return nil, errNotDat1
			}
			var e datEntry
			if err := binary.Read(r, binary.BigEndian, &e); err != nil {
				return nil, errNotDat1
			}
			extent := int64(e.Size)
			if e.Attr == datPacked {
				extent = int64(e.Packed)
			}
			if (e.Attr != datStored && e.Attr != datPacked) || int64(e.Offset)+extent > d.size {
				return nil, errNotDat1
			}
			full := name
			if dir != "." {
				full = dir + `\` + name
			}
			d.entries[datKey(full)] = e
		}
	}
	return d, nil
}

var errNotDat1 = errors.New("not a Fallout 1 DAT file")

func readName(r io.Reader) (string, error) {
	var n [1]byte
	if _, err := io.ReadFull(r, n[:]); err != nil {
		return "", err
	}
	b := make([]byte, n[0])
	if _, err := io.ReadFull(r, b); err != nil {
		return "", err
	}
	return string(b), nil
}

func (d *Dat1) Close() error { return d.f.Close() }

func (d *Dat1) Has(path string) bool {
	_, ok := d.entries[datKey(path)]
	return ok
}

func (d *Dat1) Len() int { return len(d.entries) }

// Read returns the unpacked bytes of one member.
func (d *Dat1) Read(path string) ([]byte, error) {
	e, ok := d.entries[datKey(path)]
	if !ok {
		return nil, os.ErrNotExist
	}
	n := e.Size
	if e.Attr == datPacked {
		n = e.Packed
	}
	raw := make([]byte, n)
	if _, err := d.f.ReadAt(raw, int64(e.Offset)); err != nil {
		return nil, err
	}
	if e.Attr == datStored {
		return raw, nil
	}
	return unpackBlocks(raw, int(e.Size))
}

var errBadLZSS = errors.New("damaged packed data")

// unpackBlocks decodes a member's block stream to exactly want bytes.
func unpackBlocks(src []byte, want int) ([]byte, error) {
	out := make([]byte, 0, want)
	p := 0
	for len(out) < want {
		if p+2 > len(src) {
			return nil, errBadLZSS
		}
		n := int(int16(binary.BigEndian.Uint16(src[p:])))
		p += 2
		switch {
		case n == 0:
			return nil, errBadLZSS
		case n < 0:
			k := -n
			if left := want - len(out); k > left {
				k = left // the quirk: a last stored block may overstate its count
			}
			if p+k > len(src) {
				return nil, errBadLZSS
			}
			out = append(out, src[p:p+k]...)
			p += k
		default:
			if p+n > len(src) {
				return nil, errBadLZSS
			}
			var err error
			if out, err = lzss(src[p:p+n], out, want); err != nil {
				return nil, err
			}
			p += n
		}
	}
	return out, nil
}

// lzss decodes one block, appending to out and stopping at want bytes.
func lzss(src, out []byte, want int) ([]byte, error) {
	var ring [4096]byte
	for i := range ring {
		ring[i] = ' '
	}
	r := 4078
	put := func(b byte) {
		out = append(out, b)
		ring[r] = b
		r = (r + 1) & 4095
	}
	p := 0
	for p < len(src) && len(out) < want {
		flags := src[p]
		p++
		for bit := 0; bit < 8 && p < len(src) && len(out) < want; bit++ {
			if flags>>bit&1 == 1 {
				put(src[p])
				p++
				continue
			}
			if p+2 > len(src) {
				return nil, errBadLZSS
			}
			pos := int(src[p]) | int(src[p+1]&0xF0)<<4
			length := int(src[p+1]&0x0F) + 3
			p += 2
			for k := 0; k < length && len(out) < want; k++ {
				put(ring[(pos+k)&4095])
			}
		}
	}
	return out, nil
}
