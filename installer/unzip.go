package main

import (
	"archive/zip"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"strings"
	"time"
)

// extractZip unpacks every file of one part into root. archive/zip checks
// each file's CRC as it is read, so a damaged member stops the run.
func extractZip(path, root string) (int, error) {
	zr, err := zip.OpenReader(path)
	if err != nil {
		return 0, err
	}
	defer zr.Close()
	buf := make([]byte, 1<<20)
	count := 0
	last := time.Now()
	for i, f := range zr.File {
		dst, ok := safeJoin(root, strings.TrimSuffix(f.Name, "/"))
		if !ok {
			return count, fmt.Errorf("%s holds a file with an unsafe name (%q)", filepath.Base(path), f.Name)
		}
		if strings.HasSuffix(f.Name, "/") {
			if err := os.MkdirAll(dst, 0o755); err != nil {
				return count, err
			}
			continue
		}
		if err := writeZipFile(f, dst, buf); err != nil {
			return count, fmt.Errorf("%s: %w", f.Name, err)
		}
		count++
		if time.Since(last) > time.Second {
			last = time.Now()
			fmt.Printf("\r    %d of %d files", i+1, len(zr.File))
		}
	}
	fmt.Printf("\r    %d files            \n", count)
	return count, nil
}

func writeZipFile(f *zip.File, dst string, buf []byte) error {
	if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
		return err
	}
	in, err := f.Open()
	if err != nil {
		return err
	}
	defer in.Close()
	out, err := os.Create(dst)
	if err != nil {
		return err
	}
	if _, err := io.CopyBuffer(out, in, buf); err != nil {
		out.Close()
		return err
	}
	if err := out.Close(); err != nil {
		return err
	}
	if !f.Modified.IsZero() {
		os.Chtimes(dst, f.Modified, f.Modified)
	}
	return nil
}
