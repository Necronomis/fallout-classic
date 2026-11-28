package main

import (
	"archive/zip"
	"os"
	"path/filepath"
	"testing"
)

func writeZip(t *testing.T, entries map[string]string) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "part.zip")
	f, _ := os.Create(path)
	z := zip.NewWriter(f)
	for name, body := range entries {
		w, err := z.Create(name)
		if err != nil {
			t.Fatal(err)
		}
		w.Write([]byte(body))
	}
	z.Close()
	f.Close()
	return path
}

func TestExtractZip(t *testing.T) {
	zp := writeZip(t, map[string]string{
		"Fallout 2/data/text.msg":     "hello",
		"Olympus 2207/data/savegame/": "",
	})
	root := t.TempDir()
	n, err := extractZip(zp, root)
	if err != nil || n != 1 {
		t.Fatalf("n=%d err=%v", n, err)
	}
	if b, _ := os.ReadFile(filepath.Join(root, "Fallout 2", "data", "text.msg")); string(b) != "hello" {
		t.Errorf("file body %q", b)
	}
	if st, err := os.Stat(filepath.Join(root, "Olympus 2207", "data", "savegame")); err != nil || !st.IsDir() {
		t.Error("empty folder entry was not made")
	}
}

func TestExtractZipRefusesEscapes(t *testing.T) {
	zp := writeZip(t, map[string]string{"../outside.txt": "x"})
	root := filepath.Join(t.TempDir(), "in")
	if _, err := extractZip(zp, root); err == nil {
		t.Error("a ../ name was extracted")
	}
	if _, err := os.Stat(filepath.Join(filepath.Dir(root), "outside.txt")); err == nil {
		t.Error("a file was written outside the install folder")
	}
}
