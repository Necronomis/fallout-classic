package main

import (
	"bufio"
	"encoding/binary"
	"os"
	"path/filepath"
	"runtime"
	"strings"
)

// Game is a checked Fallout or Fallout 2 install.
type Game struct {
	Kind    int // 1 or 2
	Dir     string
	Master  string // master.dat, which a small install leaves on the CD
	Critter string
	Where   string // how it was found: "Steam", "GOG", ...
}

func gameName(kind int) string {
	if kind == 1 {
		return "Fallout"
	}
	return "Fallout 2"
}

type candidate struct{ dir, where string }

const (
	steamFallout1 = "38400"
	steamFallout2 = "38410"
)

// steamCandidates looks through every Steam library under one Steam folder.
func steamCandidates(steamRoot string) []candidate {
	libs := []string{steamRoot}
	for _, vdfPath := range []string{
		filepath.Join(steamRoot, "steamapps", "libraryfolders.vdf"),
		filepath.Join(steamRoot, "config", "libraryfolders.vdf"),
	} {
		b, err := os.ReadFile(vdfPath)
		if err != nil {
			continue
		}
		if v, err := ParseVDF(string(b)); err == nil {
			libs = append(libs, SteamLibraries(v)...)
		}
	}
	var out []candidate
	for _, lib := range libs {
		lib = filepath.FromSlash(lib)
		apps := filepath.Join(lib, "steamapps")
		for id, folder := range map[string]string{steamFallout1: "Fallout", steamFallout2: "Fallout 2"} {
			if b, err := os.ReadFile(filepath.Join(apps, "appmanifest_"+id+".acf")); err == nil {
				if v, err := ParseVDF(string(b)); err == nil {
					if d := v.Kid("AppState").Get("installdir"); d != "" {
						folder = d
					}
				}
			}
			out = append(out, candidate{filepath.Join(apps, "common", folder), "Steam"})
		}
	}
	return out
}

// FindGames returns every install found, checked, grouped by game, and a note
// for each place that holds a game that cannot be used as it is.
func FindGames() (map[int][]*Game, []string) {
	found := map[int][]*Game{}
	var notes []string
	seen := map[string]bool{}
	for _, c := range platformCandidates() {
		if c.dir == "" {
			continue
		}
		dir := filepath.Clean(c.dir)
		key := dir
		if runtime.GOOS == "windows" {
			key = strings.ToLower(dir)
		}
		if real, err := filepath.EvalSymlinks(dir); err == nil {
			key = real
		}
		if seen[key] {
			continue
		}
		seen[key] = true
		g, problem := CheckGame(dir)
		switch {
		case problem == "":
			g.Where = c.where
			found[g.Kind] = append(found[g.Kind], g)
		case strings.HasPrefix(problem, smallInstall):
			notes = append(notes, dir+" ("+c.where+"): "+problem)
		}
	}
	return found, notes
}

const smallInstall = "This looks like a small install from the CD"

// CheckGame decides whether dir is a Fallout or Fallout 2 install. When it is
// not, problem says why in words a player can act on.
func CheckGame(dir string) (*Game, string) {
	if st, err := os.Stat(dir); err != nil || !st.IsDir() {
		return nil, "That folder does not exist."
	}
	g := &Game{Dir: dir, Master: findIn(dir, "master.dat"), Critter: findIn(dir, "critter.dat")}

	cfg := readCfg(dir)
	var onCD []string
	for _, f := range []struct {
		path *string
		key  string
	}{{&g.Master, "master_dat"}, {&g.Critter, "critter_dat"}} {
		if *f.path != "" {
			continue
		}
		v := cfg[f.key]
		if v == "" {
			continue
		}
		p := filepath.FromSlash(strings.ReplaceAll(v, `\`, "/"))
		if !filepath.IsAbs(p) && !(len(v) > 1 && v[1] == ':') {
			p = filepath.Join(dir, p)
		}
		if st, err := os.Stat(p); err == nil && !st.IsDir() {
			*f.path = p
		} else {
			onCD = append(onCD, v)
		}
	}
	if g.Master == "" || g.Critter == "" {
		if len(onCD) > 0 {
			return nil, smallInstall + ": the game keeps its data files (" + strings.Join(onCD, ", ") +
				") on the disc. Put the game's CD in and try again, or install the game again choosing the full (large) install."
		}
		return nil, "There is no master.dat and critter.dat in that folder. Pick the game's own folder, the one with master.dat in it."
	}

	switch {
	case isDat2(g.Master):
		g.Kind = 2
	default:
		d, err := OpenDat1(g.Master)
		if err != nil {
			return nil, "The master.dat in that folder is not one I can read. It may be damaged or from another game."
		}
		d.Close()
		g.Kind = 1
		hasExe := false
		for _, n := range []string{"falloutw.exe", "fallout.exe", "falloutwhr.exe", "data"} {
			if findIn(dir, n) != "" {
				hasExe = true
			}
		}
		if !hasExe {
			return nil, "That folder has Fallout's data files but not the game itself (no FALLOUTW.EXE or DATA folder)."
		}
	}
	return g, ""
}

// isDat2 says whether path is a Fallout 2 DAT: it ends with the directory size
// and then the archive size, which equals the file size.
func isDat2(path string) bool {
	f, err := os.Open(path)
	if err != nil {
		return false
	}
	defer f.Close()
	st, err := f.Stat()
	if err != nil || st.Size() < 8 {
		return false
	}
	var tail [8]byte
	if _, err := f.ReadAt(tail[:], st.Size()-8); err != nil {
		return false
	}
	tree := int64(binary.LittleEndian.Uint32(tail[:4]))
	total := int64(binary.LittleEndian.Uint32(tail[4:]))
	return total == st.Size() && tree < total
}

// readCfg reads the key=value lines of the game's fallout.cfg or fallout2.cfg.
func readCfg(dir string) map[string]string {
	out := map[string]string{}
	for _, name := range []string{"fallout2.cfg", "fallout.cfg"} {
		p := findIn(dir, name)
		if p == "" {
			continue
		}
		f, err := os.Open(p)
		if err != nil {
			continue
		}
		sc := bufio.NewScanner(f)
		for sc.Scan() {
			if k, v, ok := strings.Cut(sc.Text(), "="); ok {
				out[strings.ToLower(strings.TrimSpace(k))] = strings.TrimSpace(v)
			}
		}
		f.Close()
		break
	}
	return out
}
