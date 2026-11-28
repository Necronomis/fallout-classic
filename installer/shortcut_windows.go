package main

import (
	"errors"
	"os"
	"os/exec"
	"strings"
)

const canShortcut = true

// makeShortcut puts "Fallout Classic" on the desktop, pointing at target.
// Paths go through the environment so no quoting can break the script; the
// script prints where it saved the shortcut, and that file must then exist.
func makeShortcut(target, workdir string) error {
	script := `$s = (New-Object -ComObject WScript.Shell).CreateShortcut(` +
		`[Environment]::GetFolderPath('Desktop') + '\Fallout Classic.lnk'); ` +
		`$s.TargetPath = $env:FC_TARGET; $s.WorkingDirectory = $env:FC_DIR; $s.Save(); ` +
		`Write-Output $s.FullName`
	cmd := exec.Command("powershell", "-NoProfile", "-NonInteractive", "-Command", script)
	cmd.Env = append(os.Environ(), "FC_TARGET="+target, "FC_DIR="+workdir)
	out, err := cmd.CombinedOutput()
	text := strings.TrimSpace(string(out))
	if err != nil {
		if text != "" {
			return errors.New(err.Error() + ": " + text)
		}
		return err
	}
	if _, err := os.Stat(text); text == "" || err != nil {
		return errors.New("Windows PowerShell did not save it")
	}
	return nil
}

// pauseAtEnd keeps a double-clicked console window open until it is read.
const pauseAtEnd = true
