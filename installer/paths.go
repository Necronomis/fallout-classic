package main

import (
	"io/fs"
	"os"
	"path/filepath"
	"strings"
)

// normPath makes a relative path comparable whatever its case or slashes:
// "DATA\Sound/Music/01HUB.ACM" and "data/sound/music/01hub.acm" are the same file.
func normPath(p string) string {
	p = strings.ReplaceAll(p, `\`, "/")
	p = strings.Trim(p, "/")
	for strings.Contains(p, "//") {
		p = strings.ReplaceAll(p, "//", "/")
	}
	return strings.ToLower(p)
}

// FileIndex maps every file under a folder by its normalised relative path.
type FileIndex struct {
	Root  string
	files map[string]string // normPath(rel) -> real path on disk
}

func IndexFolder(root string) (*FileIndex, error) {
	// WalkDir does not go into a folder given as a symlink, so resolve it first.
	if real, err := filepath.EvalSymlinks(root); err == nil {
		root = real
	}
	ix := &FileIndex{Root: root, files: map[string]string{}}
	err := filepath.WalkDir(root, func(path string, d fs.DirEntry, err error) error {
		if err != nil {
			if path == root {
				return err
			}
			return nil // an unreadable subfolder: skip it, report missing files later
		}
		if d.Type().IsRegular() || d.Type()&fs.ModeSymlink != 0 {
			rel, _ := filepath.Rel(root, path)
			ix.files[normPath(rel)] = path
		}
		return nil
	})
	return ix, err
}

// Find returns the real path of rel, matched without regard to case or slash direction.
func (ix *FileIndex) Find(rel string) (string, bool) {
	p, ok := ix.files[normPath(rel)]
	return p, ok
}

// findIn looks for one name directly inside dir, ignoring case.
func findIn(dir, name string) string {
	ents, err := os.ReadDir(dir)
	if err != nil {
		return ""
	}
	for _, e := range ents {
		if strings.EqualFold(e.Name(), name) {
			return filepath.Join(dir, e.Name())
		}
	}
	return ""
}

// safeJoin joins a forward-slash relative path from an archive or manifest onto
// root, refusing anything that would land outside it.
func safeJoin(root, rel string) (string, bool) {
	rel = strings.ReplaceAll(rel, `\`, "/")
	if rel == "" || strings.HasPrefix(rel, "/") || filepath.IsAbs(rel) || strings.Contains(rel, ":") {
		return "", false
	}
	for _, part := range strings.Split(rel, "/") {
		if part == ".." {
			return "", false
		}
	}
	return filepath.Join(root, filepath.FromSlash(rel)), true
}

// insideProgramFiles says whether a Windows folder is under Program Files,
// where Windows blocks the games from writing their saves.
func insideProgramFiles(dir string) bool {
	d := strings.ToLower(strings.ReplaceAll(dir, "/", `\`))
	for _, part := range strings.Split(d, `\`) {
		if strings.HasPrefix(part, "program files") {
			return true
		}
	}
	for _, env := range []string{"ProgramFiles", "ProgramFiles(x86)", "ProgramW6432"} {
		if pf := strings.ToLower(os.Getenv(env)); pf != "" && strings.HasPrefix(d, strings.TrimRight(pf, `\`)+`\`) {
			return true
		}
	}
	return false
}
