package main

import (
	"bytes"
	"crypto/md5"
	"encoding/binary"
	"encoding/hex"
	"os"
	"path/filepath"
	"testing"
)

type testMember struct {
	dir, name string
	attr      uint32
	size      uint32
	packed    []byte // the bytes stored in the archive
}

// buildDat1 writes a DAT1 file the way MASTER.DAT is laid out.
func buildDat1(t *testing.T, members []testMember) string {
	t.Helper()
	var dirs []string
	seen := map[string]bool{}
	for _, m := range members {
		if !seen[m.dir] {
			seen[m.dir] = true
			dirs = append(dirs, m.dir)
		}
	}
	be := binary.BigEndian
	var head bytes.Buffer
	binary.Write(&head, be, [4]uint32{uint32(len(dirs)), 94, 0, 0x02021590})
	for _, d := range dirs {
		head.WriteByte(byte(len(d)))
		head.WriteString(d)
	}
	// Directory size first, so offsets can be filled in.
	dirSize := head.Len()
	for _, d := range dirs {
		dirSize += 16
		for _, m := range members {
			if m.dir == d {
				dirSize += 1 + len(m.name) + 16
			}
		}
	}
	var data bytes.Buffer
	off := uint32(dirSize)
	for _, d := range dirs {
		n := 0
		for _, m := range members {
			if m.dir == d {
				n++
			}
		}
		binary.Write(&head, be, [4]uint32{uint32(n), 10, 16, 7})
		for _, m := range members {
			if m.dir != d {
				continue
			}
			head.WriteByte(byte(len(m.name)))
			head.WriteString(m.name)
			packed := uint32(len(m.packed))
			if m.attr == datStored {
				packed = 0
			}
			binary.Write(&head, be, [4]uint32{m.attr, off, m.size, packed})
			data.Write(m.packed)
			off += uint32(len(m.packed))
		}
	}
	path := filepath.Join(t.TempDir(), "TEST.DAT")
	if err := os.WriteFile(path, append(head.Bytes(), data.Bytes()...), 0o644); err != nil {
		t.Fatal(err)
	}
	return path
}

func block(n int16, b []byte) []byte {
	var out bytes.Buffer
	binary.Write(&out, binary.BigEndian, n)
	out.Write(b)
	return out.Bytes()
}

func TestDat1ReadsStoredAndPacked(t *testing.T) {
	// "ABC", then a copy of 6 from ring position 4078 (0xFEE): ABCABC;
	// then 3 from position 0, which is still the spaces the ring starts with.
	lz := []byte{0x07, 'A', 'B', 'C', 0xEE, 0xF3, 0x00, 0x00}
	packed := block(int16(len(lz)), lz)
	// A stored block, then the end marker.
	packed = append(packed, block(-4, []byte("tail"))...)
	packed = append(packed, block(0, nil)...)
	want := "ABCABCABC   tail"

	// The quirk: a last stored block that claims more than the member holds.
	quirk := block(-30000, []byte("short"))

	path := buildDat1(t, []testMember{
		{".", "ROOT.TXT", datStored, 5, []byte("hello")},
		{`ART\SCENERY`, "CSTALAG2.FRM", datPacked, uint32(len(want)), packed},
		{`SOUND\MUSIC`, "Q.ACM", datPacked, 5, quirk},
	})
	d, err := OpenDat1(path)
	if err != nil {
		t.Fatal(err)
	}
	defer d.Close()
	if d.Len() != 3 {
		t.Fatalf("got %d members, want 3", d.Len())
	}
	for path, want := range map[string]string{
		"root.txt":                 "hello",
		"ART/SCENERY/CSTALAG2.FRM": want,
		`art\scenery\cstalag2.frm`: want,
		"Sound/Music/q.acm":        "short",
	} {
		got, err := d.Read(path)
		if err != nil {
			t.Fatalf("%s: %v", path, err)
		}
		if string(got) != want {
			t.Errorf("%s: got %q, want %q", path, got, want)
		}
	}
	if d.Has("ART/NOPE.FRM") {
		t.Error("Has found a member that is not there")
	}
}

func TestDat1RejectsOtherFiles(t *testing.T) {
	dir := t.TempDir()
	for name, body := range map[string][]byte{
		"empty.dat":  nil,
		"text.dat":   []byte("this is not a dat file at all, just text"),
		"zeros.dat":  make([]byte, 64),
		"noroot.dat": append(block(0, nil), []byte{0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 'X'}...),
	} {
		p := filepath.Join(dir, name)
		os.WriteFile(p, body, 0o644)
		if d, err := OpenDat1(p); err == nil {
			d.Close()
			t.Errorf("%s opened as a DAT1", name)
		}
	}
}

func TestDat1DamagedPackedData(t *testing.T) {
	// The block says 8 bytes of LZSS but a back-reference runs off the end.
	lz := []byte{0x00, 0xEE}
	path := buildDat1(t, []testMember{{".", "BAD.FRM", datPacked, 50, block(int16(len(lz)), lz)}})
	d, err := OpenDat1(path)
	if err != nil {
		t.Fatal(err)
	}
	defer d.Close()
	if _, err := d.Read("BAD.FRM"); err == nil {
		t.Error("damaged member read without an error")
	}
}

// TestDat1AgainstRealMasterDat checks every MASTER.DAT member the build takes
// against the manifest's md5. It runs only where the owner's Steam copy is.
func TestDat1AgainstRealMasterDat(t *testing.T) {
	master := "../work/games/Fallout/MASTER.DAT"
	manifest := "../release/from_your_games.json"
	if _, err := os.Stat(master); err != nil {
		t.Skip("no Fallout MASTER.DAT here")
	}
	m, err := readManifest(manifest)
	if err != nil {
		t.Fatal(err)
	}
	d, err := OpenDat1(master)
	if err != nil {
		t.Fatal(err)
	}
	defer d.Close()
	n := 0
	for _, e := range m.Entries {
		if e.Kind != "master.dat" {
			continue
		}
		b, err := d.Read(e.Source)
		if err != nil {
			t.Errorf("%s: %v", e.Source, err)
			continue
		}
		sum := md5.Sum(b)
		if hex.EncodeToString(sum[:]) != e.MD5 || int64(len(b)) != e.Size {
			t.Errorf("%s: md5/size differ from the manifest", e.Source)
		}
		n++
	}
	t.Logf("%d MASTER.DAT members checked against the manifest (of %d in the file)", n, d.Len())
	if n != 5456 {
		t.Errorf("checked %d members, want 5456", n)
	}
}
