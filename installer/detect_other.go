//go:build !windows

package main

import (
	"os"
	"path/filepath"
)

func defaultInstallDir() string {
	home, _ := os.UserHomeDir()
	return filepath.Join(home, "Games", "Fallout Classic")
}

func platformCandidates() []candidate {
	home, _ := os.UserHomeDir()
	var out []candidate
	for _, r := range []string{
		".steam/steam", ".steam/root", ".local/share/Steam",
		".var/app/com.valvesoftware.Steam/.local/share/Steam",
		"snap/steam/common/.local/share/Steam",
	} {
		out = append(out, steamCandidates(filepath.Join(home, r))...)
	}
	for _, base := range []string{
		"GOG Games", "Games", "Games/Heroic", "Games/gog",
		".wine/drive_c/GOG Games", ".wine/drive_c/Games",
	} {
		for _, name := range []string{"Fallout", "Fallout 2", "Fallout2"} {
			out = append(out, candidate{filepath.Join(home, base, name), "usual folder"})
		}
	}
	return out
}
