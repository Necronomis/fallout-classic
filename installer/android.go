package main

// Fallout Classic on Android (-android, the default in the Android build).
// The app runs this installer with the install folder in its own storage.
//
// Before installing, the folder may hold the earlier Android app's layout,
// the Fallout 2 chapter alone with master.dat at the top. Its saves and
// controller bindings are put aside in .keep and everything else of it is
// removed, so the space it took is free for the install.
//
// After installing: the saves go into the Fallout 2 chapter, the bindings
// into every chapter and the title; each chapter's config gets the phone's
// screen, touch and thumb bar settings and the item highlight (as
// tools/android_export.py gives the Fallout 2 chapter alone); the Windows
// programs and libraries, which the engine never reads, are removed; and
// .installed is written last, which tells the app the install is complete.

import (
	"bufio"
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

const (
	androidKeep      = ".keep"
	androidInstalled = ".installed"
)

// androidSettings are the phone's settings, written into every chapter's
// config and the title's. They are also the engine's defaults on Android;
// the chapters' configs set some of these keys for the PC.
var androidSettings = []iniChange{
	{"screen", "auto_resolution", "1"},
	{"screen", "auto_resolution_zoom", "112"},
	{"screen", "auto_resolution_filter", "2"},
	{"screen", "windowed", "2"},
	{"input", "touch_mode", "trackpad"},
	{"input", "touch_cursor_speed", "120"},
	{"input", "touch_hold_deadzone", "10"},
	{"input", "touch_snap_radius", "16"},
	{"input", "haptics", "60"},
	{"ui", "quick_toolbar_visible", "1"},
	{"ui", "thumb_bar", "right"},
}

// The engine's highlight toggle and the engine's gl_highlighting read their
// options from this file, relative to sfall's IniConfigFolder and then to the
// chapter folder (sfall_ini.cc, quick_actions.cc).
const highlightIni = `mods\sfall-mods.ini`

type iniChange struct{ section, key, value string }

// androidOldLayout says whether root holds the earlier one-chapter app.
func androidOldLayout(root string) bool {
	return findIn(root, "master.dat") != ""
}

// androidBefore puts the earlier app's saves and bindings aside and removes
// the rest of it. Parts and a previous run's work are left alone.
func androidBefore(root string, p *Payload) error {
	if !androidOldLayout(root) {
		return nil
	}
	fmt.Println("\nThis phone has the earlier Fallout Classic (Fallout 2 alone). Its saves and")
	fmt.Println("controller settings are kept; its other files make way for the new install.")
	keep := filepath.Join(root, androidKeep)
	if err := os.MkdirAll(keep, 0o755); err != nil {
		return err
	}
	if data := findIn(root, "data"); data != "" {
		ents, err := os.ReadDir(data)
		if err != nil {
			return fmt.Errorf("could not look for your saves: %w", err)
		}
		for _, e := range ents {
			if strings.EqualFold(e.Name(), "savegame") {
				if err := os.Rename(filepath.Join(data, e.Name()), filepath.Join(keep, "SAVEGAME")); err != nil {
					return fmt.Errorf("could not put your saves aside: %w", err)
				}
			}
		}
	}
	if ini := findIn(root, "controller.ini"); ini != "" {
		if err := os.Rename(ini, filepath.Join(keep, "controller.ini")); err != nil {
			return err
		}
	}

	spare := map[string]bool{
		strings.ToLower(androidKeep): true,
		"downloads":                  true,
		"fallout-classic-setup.log":  true,
	}
	for _, part := range p.Parts {
		spare[strings.ToLower(part.Name)] = true
	}
	ents, err := os.ReadDir(root)
	if err != nil {
		return err
	}
	for _, e := range ents {
		if spare[strings.ToLower(e.Name())] {
			continue
		}
		if err := os.RemoveAll(filepath.Join(root, e.Name())); err != nil {
			return fmt.Errorf("could not remove the earlier app's %s: %w", e.Name(), err)
		}
	}
	return nil
}

// androidAfter finishes an install for the phone; highlighting is the
// engine's gl_highlighting.int (the app's copy, which reads AlwaysOn).
func androidAfter(root, highlighting string) error {
	chapters, titleDir, err := readCollection(filepath.Join(root, "collection.ini"))
	if err != nil {
		return err
	}
	var script []byte
	if highlighting != "" {
		if script, err = os.ReadFile(highlighting); err != nil {
			return err
		}
	}

	fmt.Println("\nSetting the chapters up for the phone ...")
	dirs := append([]string{titleDir}, chapters.dirs...)
	for _, rel := range dirs {
		dir := filepath.Join(root, filepath.FromSlash(strings.ReplaceAll(rel, `\`, "/")))
		cfg := chapterConfig(dir)
		if err := iniSet(cfg, androidSettings); err != nil {
			return fmt.Errorf("%s: %w", cfg, err)
		}
		if rel != titleDir {
			if err := androidHighlight(dir, cfg, script); err != nil {
				return fmt.Errorf("%s: %w", rel, err)
			}
		}
	}

	keep := filepath.Join(root, androidKeep)
	if _, err := os.Stat(keep); err == nil {
		fo2 := chapters.byID["fallout2"]
		if fo2 == "" {
			return fmt.Errorf("collection.ini names no fallout2 chapter for your saves")
		}
		fo2Dir := filepath.Join(root, filepath.FromSlash(strings.ReplaceAll(fo2, `\`, "/")))
		if saves := filepath.Join(keep, "SAVEGAME"); exists(saves) {
			if err := mergeMove(saves, filepath.Join(chapterPatches(fo2Dir, chapterConfig(fo2Dir)), "SAVEGAME")); err != nil {
				return fmt.Errorf("moving your saves: %w", err)
			}
			fmt.Println("  Your Fallout 2 saves are in the Fallout 2 chapter.")
		}
		if ini := filepath.Join(keep, "controller.ini"); exists(ini) {
			b, err := os.ReadFile(ini)
			if err != nil {
				return err
			}
			for _, rel := range dirs {
				dst := filepath.Join(root, filepath.FromSlash(strings.ReplaceAll(rel, `\`, "/")), "controller.ini")
				if findIn(filepath.Dir(dst), "controller.ini") == "" {
					if err := os.WriteFile(dst, b, 0o644); err != nil {
						return err
					}
				}
			}
			fmt.Println("  Your controller buttons apply in every chapter.")
		}
		if err := os.RemoveAll(keep); err != nil {
			return err
		}
	}

	removed, err := removeWindowsPrograms(root)
	if err != nil {
		return err
	}
	fmt.Printf("  %s for Windows only removed.\n", files(removed))
	return os.WriteFile(filepath.Join(root, androidInstalled), []byte(Version+"\n"), 0o644)
}

// androidHighlight keeps the item highlight on without a key, as the Alt key
// it needs on a PC is not there. A chapter that brings its own gl_highlighting
// (Fallout of Nevada's, with its own options) keeps it and gets the highlight
// key for the thumb bar's LIGHT button instead.
func androidHighlight(dir, cfg string, script []byte) error {
	ownScript := ""
	if scripts := findIn(chapterPatches(dir, cfg), "scripts"); scripts != "" {
		ownScript = findIn(scripts, "gl_highlighting.int")
	}
	if ownScript != "" {
		if b, err := os.ReadFile(ownScript); err == nil && script != nil && string(b) == string(script) {
			ownScript = ""
		}
	}

	ini := resolveSfallIni(dir, highlightIni)
	if !exists(ini) {
		// The engine finds no options file: start one from the chapter's own
		// [Highlighting] section, wherever its sfall-mods.ini is.
		if err := os.MkdirAll(filepath.Dir(ini), 0o755); err != nil {
			return err
		}
		var section []iniChange
		for _, src := range []string{filepath.Join(sfallIniFolder(dir), "sfall-mods.ini"), filepath.Join(dir, "sfall-mods.ini")} {
			if p := findPath(src); p != "" {
				section = iniSection(p, "Highlighting")
				break
			}
		}
		if err := iniSet(ini, section); err != nil {
			return err
		}
	}

	if ownScript != "" {
		return nil
	}
	if script == nil {
		return fmt.Errorf("no gl_highlighting.int to give the chapter")
	}
	scripts := filepath.Join(chapterPatches(dir, cfg), "scripts")
	if s := findIn(chapterPatches(dir, cfg), "scripts"); s != "" {
		scripts = s
	}
	if err := os.MkdirAll(scripts, 0o755); err != nil {
		return err
	}
	if err := os.WriteFile(filepath.Join(scripts, "gl_highlighting.int"), script, 0o644); err != nil {
		return err
	}
	return iniSet(ini, []iniChange{{"Highlighting", "AlwaysOn", "1"}})
}

type collectionList struct {
	dirs []string
	byID map[string]string
}

// readCollection returns the chapter folders of collection.ini and its title folder.
func readCollection(path string) (collectionList, string, error) {
	ini, err := readIni(path)
	if err != nil {
		return collectionList{}, "", err
	}
	list := collectionList{byID: map[string]string{}}
	title := ini["collection"]["title_dir"]
	if title == "" {
		title = "Title"
	}
	for _, id := range strings.Split(ini["collection"]["chapters"], ",") {
		id = strings.TrimSpace(id)
		if dir := ini[strings.ToLower(id)]["dir"]; id != "" && dir != "" {
			list.dirs = append(list.dirs, dir)
			list.byID[id] = dir
		}
	}
	if len(list.dirs) == 0 {
		return list, "", fmt.Errorf("%s names no chapters", path)
	}
	return list, title, nil
}

// chapterConfig is the chapter's fallout2.cfg, or the file its ddraw.ini
// names instead with [Misc] ConfigFile.
func chapterConfig(dir string) string {
	name := "fallout2.cfg"
	if ddraw := findIn(dir, "ddraw.ini"); ddraw != "" {
		if ini, err := readIni(ddraw); err == nil && ini["misc"]["configfile"] != "" {
			name = ini["misc"]["configfile"]
		}
	}
	if p := findPath(filepath.Join(dir, name)); p != "" {
		return p
	}
	return filepath.Join(dir, name)
}

// chapterPatches is the chapter's data folder, [system] master_patches.
func chapterPatches(dir, cfg string) string {
	rel := "data"
	if ini, err := readIni(cfg); err == nil && ini["system"]["master_patches"] != "" {
		rel = ini["system"]["master_patches"]
	}
	p := filepath.Join(dir, filepath.FromSlash(strings.ReplaceAll(rel, `\`, "/")))
	if real := findPath(p); real != "" {
		return real
	}
	return p
}

// sfallIniFolder is ddraw.ini's IniConfigFolder, or the chapter folder.
func sfallIniFolder(dir string) string {
	if ddraw := findIn(dir, "ddraw.ini"); ddraw != "" {
		if ini, err := readIni(ddraw); err == nil {
			if f := strings.Trim(ini["scripts"]["iniconfigfolder"], `\/ `); f != "" {
				return filepath.Join(dir, filepath.FromSlash(strings.ReplaceAll(f, `\`, "/")))
			}
		}
	}
	return dir
}

// resolveSfallIni is the file the engine reads for a script's ini name: in
// IniConfigFolder first, then in the chapter folder. A file found in neither
// would be made in the chapter folder.
func resolveSfallIni(dir, name string) string {
	rel := filepath.FromSlash(strings.ReplaceAll(name, `\`, "/"))
	if base := sfallIniFolder(dir); base != dir {
		if p := findPath(filepath.Join(base, rel)); p != "" {
			return p
		}
	}
	if p := findPath(filepath.Join(dir, rel)); p != "" {
		return p
	}
	// Keep the case of a folder that is already there (Nevada's MODS).
	parent := filepath.Dir(filepath.Join(dir, rel))
	if real := findPath(parent); real != "" {
		return filepath.Join(real, filepath.Base(rel))
	}
	return filepath.Join(dir, rel)
}

// findPath finds a path below an existing folder whatever the case of its
// parts, as the engine does; "" when it is not there.
func findPath(path string) string {
	if exists(path) {
		return path
	}
	parent := filepath.Dir(path)
	if parent == path {
		return ""
	}
	realParent := findPath(parent)
	if realParent == "" {
		return ""
	}
	return findIn(realParent, filepath.Base(path))
}

func exists(path string) bool {
	_, err := os.Stat(path)
	return err == nil
}

// mergeMove moves the files under src into dst, keeping any dst already has.
func mergeMove(src, dst string) error {
	return filepath.WalkDir(src, func(path string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		rel, _ := filepath.Rel(src, path)
		target := filepath.Join(dst, rel)
		if d.IsDir() {
			return os.MkdirAll(target, 0o755)
		}
		if exists(target) {
			return nil
		}
		return os.Rename(path, target)
	})
}

// removeWindowsPrograms removes every .exe and .dll: the engine reads neither.
func removeWindowsPrograms(root string) (int, error) {
	count := 0
	err := filepath.WalkDir(root, func(path string, d fs.DirEntry, err error) error {
		if err != nil {
			return err
		}
		ext := strings.ToLower(filepath.Ext(d.Name()))
		if !d.IsDir() && (ext == ".exe" || ext == ".dll") {
			if err := os.Remove(path); err != nil {
				return err
			}
			count++
		}
		return nil
	})
	return count, err
}

var iniSectionLine = regexp.MustCompile(`^\s*\[([^\]]*)\]`)

// readIni reads sections and keys, both in lower case.
func readIni(path string) (map[string]map[string]string, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	out := map[string]map[string]string{}
	section := ""
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64<<10), 1<<20)
	for sc.Scan() {
		line := strings.TrimPrefix(sc.Text(), "\ufeff")
		if m := iniSectionLine.FindStringSubmatch(line); m != nil {
			section = strings.ToLower(strings.TrimSpace(m[1]))
			continue
		}
		t := strings.TrimSpace(line)
		if t == "" || t[0] == ';' || t[0] == '#' {
			continue
		}
		if k, v, ok := strings.Cut(t, "="); ok {
			if out[section] == nil {
				out[section] = map[string]string{}
			}
			if c := strings.IndexByte(v, ';'); c >= 0 {
				v = v[:c]
			}
			out[section][strings.ToLower(strings.TrimSpace(k))] = strings.TrimSpace(v)
		}
	}
	return out, sc.Err()
}

// iniSection returns one section's lines as changes, in file order.
func iniSection(path, name string) []iniChange {
	b, err := os.ReadFile(path)
	if err != nil {
		return nil
	}
	var out []iniChange
	in := false
	for _, line := range strings.Split(strings.ReplaceAll(string(b), "\r\n", "\n"), "\n") {
		line = strings.TrimPrefix(line, "\ufeff")
		if m := iniSectionLine.FindStringSubmatch(line); m != nil {
			in = strings.EqualFold(strings.TrimSpace(m[1]), name)
			continue
		}
		t := strings.TrimSpace(line)
		if !in || t == "" || t[0] == ';' || t[0] == '#' {
			continue
		}
		if k, v, ok := strings.Cut(t, "="); ok {
			out = append(out, iniChange{name, strings.TrimSpace(k), strings.TrimSpace(v)})
		}
	}
	return out
}

// iniSet sets keys without disturbing the rest of the file, as
// tools/iniset.py does: comments, order, bytes and line endings are kept; a
// key that exists is rewritten in place, a missing one goes at the end of its
// section, a missing section at the end of the file. Matching ignores case.
func iniSet(path string, changes []iniChange) error {
	raw, err := os.ReadFile(path)
	if err != nil && !os.IsNotExist(err) {
		return err
	}
	text := string(raw)
	nl := "\n"
	if strings.Contains(text, "\r\n") {
		nl = "\r\n"
	}
	lines := strings.Split(text, nl)
	if text == "" {
		lines = nil
	}
	for _, c := range changes {
		start := -1
		for i, line := range lines {
			if strings.EqualFold(strings.TrimPrefix(strings.TrimSpace(line), "\ufeff"), "["+c.section+"]") {
				start = i
				break
			}
		}
		entry := c.key + "=" + c.value
		if start == -1 {
			for len(lines) > 0 && lines[len(lines)-1] == "" {
				lines = lines[:len(lines)-1]
			}
			if len(lines) > 0 {
				lines = append(lines, "")
			}
			lines = append(lines, "["+c.section+"]", entry, "")
			continue
		}
		end := len(lines)
		for j := start + 1; j < len(lines); j++ {
			if strings.HasPrefix(strings.TrimSpace(lines[j]), "[") {
				end = j
				break
			}
		}
		key := regexp.MustCompile(`(?i)^\s*` + regexp.QuoteMeta(c.key) + `\s*=`)
		done := false
		for j := start + 1; j < end; j++ {
			if key.MatchString(lines[j]) {
				lines[j] = entry
				done = true
				break
			}
		}
		if !done {
			at := end
			for at > start+1 && strings.TrimSpace(lines[at-1]) == "" {
				at--
			}
			lines = append(lines[:at], append([]string{entry}, lines[at:]...)...)
		}
	}
	return os.WriteFile(path, []byte(strings.Join(lines, nl)), 0o644)
}
