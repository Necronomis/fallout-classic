package main

import (
	"bytes"
	"crypto/md5"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"time"
)

const manifestName = "from_your_games.json"

// Entry is one file the build takes from the player's own games.
// Kind "copy": Source is a file in the game's folder.
// Kind "master.dat": Source is a member of Fallout 1's MASTER.DAT.
type Entry struct {
	Target string `json:"target"`
	Game   string `json:"game"` // "fallout1" or "fallout2"
	Kind   string `json:"kind"`
	Source string `json:"source"`
	MD5    string `json:"md5"`
	Size   int64  `json:"size"`
}

type Manifest struct {
	Version int     `json:"version"`
	Entries []Entry `json:"entries"`
}

func readManifest(path string) (*Manifest, error) {
	b, err := os.ReadFile(path)
	if err != nil {
		return nil, err
	}
	return parseManifest(b, path)
}

func parseManifest(b []byte, name string) (*Manifest, error) {
	var m Manifest
	if err := json.Unmarshal(b, &m); err != nil || len(m.Entries) == 0 {
		return nil, fmt.Errorf("%s is not readable", name)
	}
	return &m, nil
}

// purpose names the part of the collection a target file belongs to.
func purpose(target string) string {
	t := strings.ToLower(target)
	for _, p := range []struct{ prefix, name string }{
		{"fallout 2/fallout1in2/", "Fallout (the first game, played on the Fallout 2 engine)"},
		{"fallout 2/nevada mod (extended)/", "Fallout of Nevada"},
		{"fallout 2/resurrection/", "Fallout: Resurrection"},
		{"fallout sonora/", "Fallout: Sonora"},
		{"olympus 2207/", "Olympus 2207"},
		{"fallout 2/", "Fallout 2"},
	} {
		if strings.HasPrefix(t, p.prefix) {
			return p.name
		}
	}
	return "Fallout Classic"
}

type Outcome struct {
	Written    int
	Mismatched []Entry // written, but not the same bytes as the build
	Missing    []Entry // not found in the player's games
}

// ApplyGames writes every manifest file from the player's games into root.
func ApplyGames(m *Manifest, root string, fo1, fo2 *Game) (*Outcome, error) {
	ix1, err := IndexFolder(fo1.Dir)
	if err != nil {
		return nil, err
	}
	ix2, err := IndexFolder(fo2.Dir)
	if err != nil {
		return nil, err
	}
	master, err := OpenDat1(fo1.Master)
	if err != nil {
		return nil, err
	}
	defer master.Close()
	var critter *Dat1
	if c, err := OpenDat1(fo1.Critter); err == nil {
		critter = c
		defer c.Close()
	}

	// fromDat finds a member in Fallout 1's MASTER.DAT, then CRITTER.DAT.
	fromDat := func(member string) ([]byte, bool, error) {
		for _, d := range []*Dat1{master, critter} {
			if d != nil && d.Has(member) {
				b, err := d.Read(member)
				return b, true, err
			}
		}
		return nil, false, nil
	}

	out := &Outcome{}
	last := time.Now()
	for i, e := range m.Entries {
		if time.Since(last) > time.Second {
			last = time.Now()
			fmt.Printf("\r    %d of %d files", i, len(m.Entries))
		}
		dst, ok := safeJoin(root, e.Target)
		if !ok {
			return nil, fmt.Errorf("the file list names an unsafe path (%q)", e.Target)
		}
		var src io.Reader
		var closer io.Closer
		switch {
		case e.Kind == "master.dat" && e.Game == "fallout1":
			b, found, err := fromDat(e.Source)
			if err != nil {
				return nil, fmt.Errorf("reading %s from Fallout's MASTER.DAT: %w", e.Source, err)
			}
			if found {
				src = bytes.NewReader(b)
			}
		case e.Kind == "copy":
			g, ix := fo1, ix1
			if e.Game == "fallout2" {
				g, ix = fo2, ix2
			}
			path := ""
			switch normPath(e.Source) {
			case "master.dat":
				path = g.Master
			case "critter.dat":
				path = g.Critter
			default:
				path, _ = ix.Find(e.Source)
			}
			if path != "" {
				f, err := os.Open(path)
				if err != nil {
					return nil, err
				}
				src, closer = f, f
			} else if e.Game == "fallout1" && strings.HasPrefix(normPath(e.Source), "data/") {
				// Some releases keep these inside the DAT files instead of in DATA.
				b, found, err := fromDat(strings.TrimPrefix(normPath(e.Source), "data/"))
				if err != nil {
					return nil, err
				}
				if found {
					src = bytes.NewReader(b)
				}
			}
		default:
			return nil, fmt.Errorf("the file list has an entry this installer does not understand (%s, %s)", e.Game, e.Kind)
		}
		if src == nil {
			out.Missing = append(out.Missing, e)
			continue
		}
		sum, err := writeWithMD5(dst, src)
		if closer != nil {
			closer.Close()
		}
		if err != nil {
			return nil, fmt.Errorf("writing %s: %w", dst, err)
		}
		out.Written++
		if sum != e.MD5 {
			out.Mismatched = append(out.Mismatched, e)
		}
	}
	fmt.Printf("\r    %d of %d files        \n", len(m.Entries), len(m.Entries))
	return out, nil
}

func writeWithMD5(dst string, src io.Reader) (string, error) {
	if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
		return "", err
	}
	out, err := os.Create(dst)
	if err != nil {
		return "", err
	}
	h := md5.New()
	if _, err := io.Copy(io.MultiWriter(out, h), src); err != nil {
		out.Close()
		return "", err
	}
	if err := out.Close(); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// isCoreDataFile picks out the Fallout 2 data files the Restoration Project is built on.
func isCoreDataFile(e Entry) bool {
	if e.Game != "fallout2" {
		return false
	}
	switch normPath(e.Source) {
	case "master.dat", "critter.dat", "patch000.dat":
		return true
	}
	return false
}
