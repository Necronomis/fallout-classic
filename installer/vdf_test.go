package main

import (
	"os"
	"path/filepath"
	"reflect"
	"testing"
)

const newLibraries = `"libraryfolders"
{
	"0"
	{
		"path"		"C:\\Program Files (x86)\\Steam"
		"label"		""
		"contentid"		"1234"
		"apps"
		{
			"228980"		"123"
		}
	}
	"1"
	{
		"path"		"D:\\SteamLibrary"
		"apps"
		{
			"38400"		"600000000"
			"38410"		"700000000"
		}
	}
}
`

const oldLibraries = `"LibraryFolders"
{
	// written by older Steam clients
	"TimeNextStatsReport"		"1234567890"
	"ContentStatsID"		"-123"
	"1"		"D:\\Games\\Steam Library"
	"2"		"E:\\SteamLibrary"
}
`

func TestVDFLibraries(t *testing.T) {
	for name, c := range map[string]struct {
		text string
		want []string
	}{
		"new form": {newLibraries, []string{`C:\Program Files (x86)\Steam`, `D:\SteamLibrary`}},
		"old form": {oldLibraries, []string{`D:\Games\Steam Library`, `E:\SteamLibrary`}},
	} {
		v, err := ParseVDF(c.text)
		if err != nil {
			t.Fatalf("%s: %v", name, err)
		}
		if got := SteamLibraries(v); !reflect.DeepEqual(got, c.want) {
			t.Errorf("%s: got %q, want %q", name, got, c.want)
		}
	}
}

func TestVDFAppManifest(t *testing.T) {
	acf := `"AppState"
{
	"appid"		"38410"
	"name"		"Fallout 2: A Post Nuclear Role Playing Game"
	"installdir"		"Fallout 2"
	"UserConfig" { "language" "english" }
	"quoted"	"say \"hi\"\tthere"
	bare	value [$WIN32]
}`
	v, err := ParseVDF(acf)
	if err != nil {
		t.Fatal(err)
	}
	app := v.Kid("appstate")
	if got := app.Get("InstallDir"); got != "Fallout 2" {
		t.Errorf("installdir = %q", got)
	}
	if got := app.Kid("userconfig").Get("language"); got != "english" {
		t.Errorf("language = %q", got)
	}
	if got := app.Get("quoted"); got != "say \"hi\"\tthere" {
		t.Errorf("escapes: %q", got)
	}
	if got := app.Get("bare"); got != "value" {
		t.Errorf("bare = %q", got)
	}
}

func TestVDFBroken(t *testing.T) {
	for _, s := range []string{`"a" {`, `"a" "b" }`, `"a`, `"a" { "b" }`, `{`} {
		if _, err := ParseVDF(s); err == nil {
			t.Errorf("%q parsed without an error", s)
		}
	}
}

// TestSteamCandidates lays out a fake Steam folder with a second library and
// an app manifest that names a non-default folder.
func TestSteamCandidates(t *testing.T) {
	root := t.TempDir()
	steam := filepath.Join(root, "Steam")
	lib := filepath.Join(root, "Lib2")
	os.MkdirAll(filepath.Join(steam, "steamapps"), 0o755)
	os.MkdirAll(filepath.Join(lib, "steamapps"), 0o755)
	os.WriteFile(filepath.Join(steam, "steamapps", "libraryfolders.vdf"),
		[]byte(`"libraryfolders" { "0" { "path" "`+filepath.ToSlash(steam)+`" } "1" { "path" "`+filepath.ToSlash(lib)+`" } }`), 0o644)
	os.WriteFile(filepath.Join(lib, "steamapps", "appmanifest_38410.acf"),
		[]byte(`"AppState" { "appid" "38410" "installdir" "Fallout2Custom" }`), 0o644)
	got := map[string]bool{}
	for _, c := range steamCandidates(steam) {
		got[filepath.Clean(c.dir)] = true
	}
	for _, want := range []string{
		filepath.Join(steam, "steamapps", "common", "Fallout"),
		filepath.Join(lib, "steamapps", "common", "Fallout"),
		filepath.Join(lib, "steamapps", "common", "Fallout2Custom"),
	} {
		if !got[want] {
			t.Errorf("missing candidate %s (got %v)", want, got)
		}
	}
}
