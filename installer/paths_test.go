package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestNormPath(t *testing.T) {
	for in, want := range map[string]string{
		`DATA\SOUND\MUSIC\01HUB.ACM`:  "data/sound/music/01hub.acm",
		"data/Sound//Music/01hub.ACM": "data/sound/music/01hub.acm",
		`\Extras\ScrnSet.msg`:         "extras/scrnset.msg",
		"f2_res_Config.exe":           "f2_res_config.exe",
	} {
		if got := normPath(in); got != want {
			t.Errorf("normPath(%q) = %q, want %q", in, got, want)
		}
	}
}

func TestFileIndexIgnoresCaseAndSlashes(t *testing.T) {
	root := t.TempDir()
	p := filepath.Join(root, "DATA", "Sound", "music", "01Hub.acm")
	os.MkdirAll(filepath.Dir(p), 0o755)
	os.WriteFile(p, []byte("x"), 0o644)
	os.WriteFile(filepath.Join(root, "f2_res_Config.exe"), []byte("y"), 0o644)
	ix, err := IndexFolder(root)
	if err != nil {
		t.Fatal(err)
	}
	for _, q := range []string{`DATA\SOUND\MUSIC\01HUB.ACM`, "data/sound/music/01hub.acm", "Data/Sound/Music/01HUB.ACM"} {
		if got, ok := ix.Find(q); !ok || got != p {
			t.Errorf("Find(%q) = %q, %v", q, got, ok)
		}
	}
	if _, ok := ix.Find("F2_RES_CONFIG.EXE"); !ok {
		t.Error("root file not found by another case")
	}
	if _, ok := ix.Find("data/sound/music/02mstrlr.acm"); ok {
		t.Error("found a file that is not there")
	}
	if got := findIn(root, "f2_RES_config.EXE"); got != filepath.Join(root, "f2_res_Config.exe") {
		t.Errorf("findIn = %q", got)
	}
}

func TestSafeJoin(t *testing.T) {
	root := t.TempDir()
	for rel, ok := range map[string]bool{
		"Fallout 2/Fallout1in2/data/art/a.frm": true,
		`Fallout 2\master.dat`:                 true,
		"../evil.exe":                          false,
		"a/../../evil":                         false,
		"/etc/passwd":                          false,
		`C:\Windows\evil.dll`:                  false,
		"":                                     false,
	} {
		if _, got := safeJoin(root, rel); got != ok {
			t.Errorf("safeJoin(%q) ok = %v, want %v", rel, got, ok)
		}
	}
}

func TestInsideProgramFiles(t *testing.T) {
	for dir, want := range map[string]bool{
		`C:\Program Files\Fallout Classic`:       true,
		`C:\Program Files (x86)\Fallout Classic`: true,
		`c:/program files/x`:                     true,
		`C:\Games\Fallout Classic`:               false,
		`D:\My Program Filesystem\x`:             false,
		"/home/deck/Games/Fallout Classic":       false,
	} {
		if got := insideProgramFiles(dir); got != want {
			t.Errorf("insideProgramFiles(%q) = %v, want %v", dir, got, want)
		}
	}
}

func TestPurpose(t *testing.T) {
	for target, want := range map[string]string{
		"Fallout 2/Fallout1in2/data/art/scenery/cstalag2.frm": "Fallout (the first game, played on the Fallout 2 engine)",
		"Fallout 2/master.dat":                                "Fallout 2",
		"Fallout Sonora/data/x":                               "Fallout: Sonora",
		"Fallout 2/Nevada Mod (Extended)/x":                   "Fallout of Nevada",
	} {
		if got := purpose(target); got != want {
			t.Errorf("purpose(%q) = %q", target, got)
		}
	}
}

func TestCheckGameOnRealInstalls(t *testing.T) {
	for dir, kind := range map[string]int{"../work/games/Fallout": 1, "../work/games/Fallout 2": 2} {
		if _, err := os.Stat(dir); err != nil {
			t.Skip("no game installs here")
		}
		g, problem := CheckGame(dir)
		if problem != "" || g.Kind != kind {
			t.Errorf("%s: kind %v, problem %q", dir, g, problem)
		}
	}
	if _, problem := CheckGame(t.TempDir()); problem == "" {
		t.Error("an empty folder passed as a game")
	}
}

func TestCheckGameSmallInstall(t *testing.T) {
	dir := t.TempDir()
	os.WriteFile(filepath.Join(dir, "FALLOUTW.EXE"), []byte("x"), 0o644)
	os.WriteFile(filepath.Join(dir, "fallout.cfg"), []byte("[system]\nmaster_dat=Q:\\MASTER.DAT\ncritter_dat=Q:\\CRITTER.DAT\n"), 0o644)
	_, problem := CheckGame(dir)
	if problem == "" || !strings.Contains(problem, "small install") {
		t.Errorf("problem = %q", problem)
	}
}

func TestFileIndexThroughSymlinkedFolder(t *testing.T) {
	real := t.TempDir()
	os.MkdirAll(filepath.Join(real, "DATA"), 0o755)
	os.WriteFile(filepath.Join(real, "DATA", "A.TXT"), []byte("x"), 0o644)
	link := filepath.Join(t.TempDir(), "Fallout")
	if err := os.Symlink(real, link); err != nil {
		t.Skip("no symlinks here")
	}
	ix, err := IndexFolder(link)
	if err != nil {
		t.Fatal(err)
	}
	if _, ok := ix.Find("data/a.txt"); !ok {
		t.Error("a game folder reached through a symlink was not indexed")
	}
}
