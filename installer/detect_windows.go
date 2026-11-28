package main

import (
	"os"
	"path/filepath"
	"strings"

	"golang.org/x/sys/windows/registry"
)

func defaultInstallDir() string { return `C:\Games\Fallout Classic` }

func regString(root registry.Key, path, name string) string {
	k, err := registry.OpenKey(root, path, registry.QUERY_VALUE)
	if err != nil {
		return ""
	}
	defer k.Close()
	v, _, err := k.GetStringValue(name)
	if err != nil {
		return ""
	}
	return v
}

// regSubkeys calls fn with each subkey of root\path.
func regSubkeys(root registry.Key, path string, fn func(k registry.Key, name string)) {
	k, err := registry.OpenKey(root, path, registry.ENUMERATE_SUB_KEYS)
	if err != nil {
		return
	}
	names, _ := k.ReadSubKeyNames(-1)
	k.Close()
	for _, n := range names {
		sub, err := registry.OpenKey(root, path+`\`+n, registry.QUERY_VALUE|registry.ENUMERATE_SUB_KEYS)
		if err != nil {
			continue
		}
		fn(sub, n)
		sub.Close()
	}
}

func valueOf(k registry.Key, name string) string {
	v, _, err := k.GetStringValue(name)
	if err != nil {
		return ""
	}
	return v
}

// folderValues returns every string value of k that names a folder (or a file, as its folder).
func folderValues(k registry.Key) []string {
	names, _ := k.ReadValueNames(-1)
	var out []string
	for _, n := range names {
		v := strings.Trim(valueOf(k, n), `"`)
		if len(v) < 3 || v[1] != ':' {
			continue
		}
		if st, err := os.Stat(v); err == nil {
			if !st.IsDir() {
				v = filepath.Dir(v)
			}
			out = append(out, v)
		}
	}
	return out
}

func platformCandidates() []candidate {
	var out []candidate
	hklm, hkcu := registry.LOCAL_MACHINE, registry.CURRENT_USER

	// Steam
	var roots []string
	roots = append(roots, regString(hkcu, `Software\Valve\Steam`, "SteamPath"))
	roots = append(roots, regString(hklm, `SOFTWARE\WOW6432Node\Valve\Steam`, "InstallPath"))
	roots = append(roots, regString(hklm, `SOFTWARE\Valve\Steam`, "InstallPath"))
	for _, r := range roots {
		if r != "" {
			out = append(out, steamCandidates(filepath.FromSlash(r))...)
		}
	}

	// GOG
	for _, base := range []string{`SOFTWARE\WOW6432Node\GOG.com\Games`, `SOFTWARE\GOG.com\Games`} {
		regSubkeys(hklm, base, func(k registry.Key, _ string) {
			if strings.Contains(strings.ToLower(valueOf(k, "gameName")), "fallout") {
				out = append(out, candidate{valueOf(k, "path"), "GOG"})
			}
		})
	}
	// Anything that registered an uninstaller called Fallout (GOG, discs, other stores).
	for _, root := range []registry.Key{hklm, hkcu} {
		for _, base := range []string{
			`SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall`,
			`SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall`,
		} {
			regSubkeys(root, base, func(k registry.Key, _ string) {
				name := strings.ToLower(valueOf(k, "DisplayName"))
				if !strings.Contains(name, "fallout") {
					return
				}
				where := "installed program"
				if strings.Contains(strings.ToLower(valueOf(k, "Publisher")), "gog") {
					where = "GOG"
				}
				out = append(out, candidate{valueOf(k, "InstallLocation"), where})
			})
		}
	}
	// The original discs' installers wrote Interplay keys.
	for _, base := range []string{`SOFTWARE\Interplay`, `SOFTWARE\WOW6432Node\Interplay`} {
		regSubkeys(hklm, base, func(k registry.Key, name string) {
			if !strings.Contains(strings.ToLower(name), "fallout") {
				return
			}
			for _, d := range folderValues(k) {
				out = append(out, candidate{d, "CD install"})
			}
			regSubkeys(hklm, base+`\`+name, func(sub registry.Key, _ string) {
				for _, d := range folderValues(sub) {
					out = append(out, candidate{d, "CD install"})
				}
			})
		})
	}

	// Usual folders on every drive.
	common := []string{
		`GOG Games\Fallout`, `GOG Games\Fallout 2`,
		`Program Files (x86)\GOG Galaxy\Games\Fallout`, `Program Files (x86)\GOG Galaxy\Games\Fallout 2`,
		`SteamLibrary\steamapps\common\Fallout`, `SteamLibrary\steamapps\common\Fallout 2`,
		`Program Files (x86)\Steam\steamapps\common\Fallout`, `Program Files (x86)\Steam\steamapps\common\Fallout 2`,
		`Games\Fallout`, `Games\Fallout 2`, `Games\Fallout2`,
		`Fallout`, `Fallout 2`, `Fallout2`,
		`Interplay\Fallout`, `Interplay\Fallout2`, `Interplay\Fallout 2`,
		`Program Files (x86)\Interplay\Fallout`, `Program Files (x86)\Interplay\Fallout2`,
		`Program Files\Interplay\Fallout`, `Program Files\Interplay\Fallout2`,
		`Black Isle\Fallout2`, `Program Files (x86)\Black Isle\Fallout2`,
	}
	for c := 'C'; c <= 'Z'; c++ {
		drive := string(c) + `:\`
		if _, err := os.Stat(drive); err != nil {
			continue
		}
		for _, p := range common {
			out = append(out, candidate{drive + p, "usual folder"})
		}
	}
	return out
}
