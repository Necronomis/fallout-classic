package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func write(t *testing.T, path, text string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(path, []byte(text), 0o644); err != nil {
		t.Fatal(err)
	}
}

func read(t *testing.T, path string) string {
	t.Helper()
	b, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	return string(b)
}

func TestIniSet(t *testing.T) {
	path := filepath.Join(t.TempDir(), "a.cfg")
	write(t, path, "\ufeff[screen]\r\n; note\r\nWindowed=1\r\n\r\n[ui]\r\nx=1\r\n")
	if err := iniSet(path, []iniChange{{"screen", "windowed", "2"}, {"screen", "auto_resolution", "1"}, {"input", "haptics", "60"}}); err != nil {
		t.Fatal(err)
	}
	want := "\ufeff[screen]\r\n; note\r\nwindowed=2\r\nauto_resolution=1\r\n\r\n[ui]\r\nx=1\r\n\r\n[input]\r\nhaptics=60\r\n"
	if got := read(t, path); got != want {
		t.Fatalf("got %q\nwant %q", got, want)
	}
}

// A collection of three chapters the way the release has them: one reading
// mods\sfall-mods.ini, one with its own gl_highlighting and a sfall-mods.ini
// at the top (Nevada), one whose IniConfigFolder holds it (Olympus).
func TestAndroidAfter(t *testing.T) {
	root := t.TempDir()
	write(t, filepath.Join(root, "collection.ini"), "[collection]\r\ntitle_dir=Title\r\nchapters=fallout2,nevada,olympus\r\n"+
		"[fallout2]\r\ndir=Fallout 2\r\n[nevada]\r\ndir=Fallout 2\\Nevada\r\n[olympus]\r\ndir=Olympus\r\n")
	write(t, filepath.Join(root, "Title", "fallout2.cfg"), "[screen]\r\nwindowed=2\r\n")
	write(t, filepath.Join(root, "Fallout 2", "fallout2.cfg"), "[system]\r\nmaster_patches=data\r\n")
	write(t, filepath.Join(root, "Fallout 2", "mods", "sfall-mods.ini"), "[Highlighting]\r\nKey=56\r\n")
	write(t, filepath.Join(root, "Fallout 2", "fallout2.exe"), "MZ")
	write(t, filepath.Join(root, "Fallout 2", "Nevada", "ddraw.ini"), "[Misc]\r\nConfigFile=Nevada.cfg\r\n")
	write(t, filepath.Join(root, "Fallout 2", "Nevada", "Nevada.cfg"), "[system]\r\nmaster_patches=data\r\n")
	write(t, filepath.Join(root, "Fallout 2", "Nevada", "DATA", "SCRIPTS", "gl_highlighting.int"), "nevada's own")
	write(t, filepath.Join(root, "Fallout 2", "Nevada", "sfall-mods.ini"), "[Highlighting]\r\nKey=56\r\nFog=1\r\n[Other]\r\na=1\r\n")
	os.MkdirAll(filepath.Join(root, "Fallout 2", "Nevada", "MODS"), 0o755)
	write(t, filepath.Join(root, "Olympus", "ddraw.ini"), "[Misc]\r\nConfigFile=olympus.cfg\r\n[Scripts]\r\nIniConfigFolder=sfall\\\r\n")
	write(t, filepath.Join(root, "Olympus", "olympus.cfg"), "")
	write(t, filepath.Join(root, "Olympus", "sfall", "sfall-mods.ini"), "\ufeff[Highlighting]\r\nKey=56\r\n")
	write(t, filepath.Join(root, androidKeep, "SAVEGAME", "SLOT01", "SAVE.DAT"), "save")
	write(t, filepath.Join(root, androidKeep, "controller.ini"), "[buttons]\r\na=left_click\r\n")
	script := filepath.Join(t.TempDir(), "gl_highlighting.int")
	write(t, script, "engine's")

	if err := androidAfter(root, script); err != nil {
		t.Fatal(err)
	}

	for _, cfg := range []string{"Title/fallout2.cfg", "Fallout 2/fallout2.cfg", "Fallout 2/Nevada/Nevada.cfg", "Olympus/olympus.cfg"} {
		if s := read(t, filepath.Join(root, cfg)); !strings.Contains(s, "auto_resolution=1") || !strings.Contains(s, "thumb_bar=right") {
			t.Errorf("%s: %q", cfg, s)
		}
	}
	if s := read(t, filepath.Join(root, "Fallout 2", "mods", "sfall-mods.ini")); !strings.Contains(s, "Key=56\r\nAlwaysOn=1") {
		t.Errorf("Fallout 2 sfall-mods.ini: %q", s)
	}
	if s := read(t, filepath.Join(root, "Fallout 2", "data", "scripts", "gl_highlighting.int")); s != "engine's" {
		t.Errorf("Fallout 2 script: %q", s)
	}
	if s := read(t, filepath.Join(root, "Fallout 2", "Nevada", "DATA", "SCRIPTS", "gl_highlighting.int")); s != "nevada's own" {
		t.Errorf("Nevada's script replaced: %q", s)
	}
	if s := read(t, filepath.Join(root, "Fallout 2", "Nevada", "MODS", "sfall-mods.ini")); s != "[Highlighting]\nKey=56\nFog=1\n" {
		t.Errorf("Nevada MODS/sfall-mods.ini: %q", s)
	}
	if s := read(t, filepath.Join(root, "Olympus", "mods", "sfall-mods.ini")); s != "[Highlighting]\nKey=56\nAlwaysOn=1\n" {
		t.Errorf("Olympus mods/sfall-mods.ini: %q", s)
	}
	if s := read(t, filepath.Join(root, "Fallout 2", "data", "SAVEGAME", "SLOT01", "SAVE.DAT")); s != "save" {
		t.Errorf("save: %q", s)
	}
	for _, dir := range []string{"Title", "Fallout 2", "Fallout 2/Nevada", "Olympus"} {
		if !exists(filepath.Join(root, dir, "controller.ini")) {
			t.Errorf("%s: no controller.ini", dir)
		}
	}
	if exists(filepath.Join(root, "Fallout 2", "fallout2.exe")) || exists(filepath.Join(root, androidKeep)) || !exists(filepath.Join(root, androidInstalled)) {
		t.Error("exe left, .keep left or .installed missing")
	}
}

func TestAndroidBefore(t *testing.T) {
	root := t.TempDir()
	p := &Payload{Parts: []Part{{Name: "part01.zip"}}}
	write(t, filepath.Join(root, "master.dat"), "")
	write(t, filepath.Join(root, "data", "SAVEGAME", "SLOT01", "SAVE.DAT"), "save")
	write(t, filepath.Join(root, "data", "MAPS", "x.sav"), "")
	write(t, filepath.Join(root, "controller.ini"), "c")
	write(t, filepath.Join(root, "part01.zip"), "z")
	write(t, filepath.Join(root, "downloads", "part02.zip"), "z")
	if err := androidBefore(root, p); err != nil {
		t.Fatal(err)
	}
	ents, _ := os.ReadDir(root)
	var names []string
	for _, e := range ents {
		names = append(names, e.Name())
	}
	if strings.Join(names, ",") != ".keep,downloads,part01.zip" {
		t.Errorf("left %v", names)
	}
	if read(t, filepath.Join(root, androidKeep, "SAVEGAME", "SLOT01", "SAVE.DAT")) != "save" || read(t, filepath.Join(root, androidKeep, "controller.ini")) != "c" {
		t.Error("saves or bindings not kept")
	}
}
