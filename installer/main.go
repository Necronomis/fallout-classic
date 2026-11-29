// fallout-classic-setup installs Fallout Classic: it downloads the release
// parts, unpacks them, and adds the files that must come from the player's
// own copies of Fallout and Fallout 2.
package main

import (
	"bufio"
	"flag"
	"fmt"
	"io"
	"os"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
)

var (
	in      = bufio.NewReader(os.Stdin)
	answerY bool // -yes: take every default without asking
)

// ask prints a question and returns the answer, or def for an empty answer.
func ask(question, def string) string {
	if def != "" {
		fmt.Printf("%s [%s]: ", question, def)
	} else {
		fmt.Printf("%s: ", question)
	}
	if answerY {
		fmt.Println(def)
		return def
	}
	line, err := in.ReadString('\n')
	line = strings.TrimSpace(line)
	if err == io.EOF && line == "" {
		fmt.Println()
		if def == "" {
			fail("No answer was given, so I stopped.")
		}
		return def
	}
	if line == "" {
		return def
	}
	return line
}

func yes(question string, def bool) bool {
	d := "Y/n"
	if !def {
		d = "y/N"
	}
	for {
		switch strings.ToLower(ask(question, d)) {
		case strings.ToLower(d):
			return def
		case "y", "yes":
			return true
		case "n", "no":
			return false
		}
		fmt.Println("  Please answer y or n.")
	}
}

func fail(msg string) {
	fmt.Println()
	fmt.Println("Setup stopped: " + msg)
	pause()
	os.Exit(1)
}

func pause() {
	if pauseAtEnd && !answerY {
		fmt.Print("\nPress Enter to close this window.")
		in.ReadString('\n')
	}
}

func expandHome(p string) string {
	if p == "~" || strings.HasPrefix(p, "~/") {
		home, _ := os.UserHomeDir()
		return filepath.Join(home, p[1:])
	}
	return p
}

func main() {
	dirFlag := flag.String("dir", "", "install folder (skips the question)")
	fo1Flag := flag.String("fallout", "", "your Fallout folder (skips the search)")
	fo2Flag := flag.String("fallout2", "", "your Fallout 2 folder (skips the search)")
	partsFlag := flag.String("parts", "", "a folder that already holds the downloaded parts")
	flag.BoolVar(&answerY, "yes", false, "take every default answer without asking")
	androidFlag := flag.Bool("android", runtime.GOOS == "android", "install for the Android app (see android.go)")
	highlightFlag := flag.String("highlighting", "", "with -android: the engine's gl_highlighting.int")
	flag.Parse()

	fmt.Printf("Fallout Classic %s setup\n\n", Version)
	if runtime.GOOS == "android" {
		fmt.Println("This puts Fallout Classic on this phone. It needs your own copies of")
	} else {
		fmt.Println("This puts Fallout Classic on your computer. It needs your own copies of")
	}
	fmt.Println("Fallout and Fallout 2 (Steam, GOG or the original discs) and downloads")
	fmt.Println("the rest, about 8 GB.")
	fmt.Println()

	root := chooseInstallDir(*dirFlag)

	fmt.Println("\nLooking for Fallout and Fallout 2 ...")
	found, notes := FindGames()
	for _, n := range notes {
		fmt.Println("  Found a game in " + n)
	}
	fo1 := chooseGame(1, *fo1Flag, found[1])
	fo2 := chooseGame(2, *fo2Flag, found[2])

	downloads := filepath.Join(root, "downloads")
	var lookIn []string
	if exe, err := os.Executable(); err == nil {
		lookIn = append(lookIn, filepath.Dir(exe))
	}
	if wd, err := os.Getwd(); err == nil {
		lookIn = append(lookIn, wd)
	}
	if *partsFlag != "" {
		lookIn = append(lookIn, *partsFlag)
	}
	fetch := NewFetcher(downloads, lookIn)

	fmt.Println("\nGetting the list of files ...")
	payload, err := fetch.LoadPayload()
	if err != nil {
		fail(err.Error())
	}
	manifest, err := fetch.LoadManifest()
	if err != nil {
		fail(err.Error())
	}
	var total int64
	for _, p := range payload.Parts {
		total += p.Size
	}
	fmt.Printf("Fallout Classic comes in %d parts, %s in all. Parts already downloaded are used as they are.\n", len(payload.Parts), mb(total))

	prepareAndroidUpgrade := func() {
		if *androidFlag {
			if err := androidBefore(root, payload); err != nil {
				fail(err.Error())
			}
		}
	}
	if plan := planSpace(root, fetch, payload); plan.oneAtATime {
		fmt.Printf("There is not room for all the parts and the game together (%s free), so each part is\n", mb(plan.free))
		fmt.Printf("unpacked as soon as it is here and then deleted. The install needs about %s free at most.\n", mb(plan.peak))
		if plan.free >= 0 && plan.free < plan.peak {
			fail(fmt.Sprintf("there is only %s free in %s and the install needs about %s. Make room and run it again: "+
				"what is done so far is kept.", mb(plan.free), root, mb(plan.peak)))
		}
		prepareAndroidUpgrade()
		unpackOneAtATime(fetch, payload, root)
	} else {
		paths := make([]string, len(payload.Parts))
		for i, p := range payload.Parts {
			path, err := fetch.Part(i+1, len(payload.Parts), p)
			if err != nil {
				fail(err.Error())
			}
			paths[i] = path
		}

		prepareAndroidUpgrade()
		fmt.Printf("\nUnpacking into %s ...\n", root)
		for i, path := range paths {
			fmt.Printf("  Part %d of %d\n", i+1, len(paths))
			if _, err := extractZip(path, root); err != nil {
				fail(fmt.Sprintf("unpacking %s went wrong: %v. Run the installer again to retry.", filepath.Base(path), err))
			}
		}
	}

	fmt.Printf("\nAdding the files from your own Fallout and Fallout 2 ...\n")
	outcome, err := ApplyGames(manifest, root, fo1, fo2)
	if err != nil {
		fail(err.Error())
	}
	logPath := writeReport(root, fo1, fo2, outcome)
	if *androidFlag {
		if err := androidAfter(root, *highlightFlag); err != nil {
			fail(err.Error())
		}
	}

	exe := filepath.Join(root, "Fallout Classic.exe")
	if canShortcut {
		fmt.Println()
		if yes("Put a Fallout Classic shortcut on your desktop?", true) {
			if err := makeShortcut(exe, root); err != nil {
				fmt.Println("  I could not make the shortcut (" + err.Error() + "). You can start the game from " + exe)
			} else {
				fmt.Println("  Done.")
			}
		}
	}

	finishUnpacked(downloads)
	offerCleanup(downloads, payload)
	summary(root, outcome, logPath)
	pause()
}

func chooseInstallDir(given string) string {
	for {
		dir := given
		if dir == "" {
			dir = ask("Where should Fallout Classic go?", defaultInstallDir())
		}
		dir = expandHome(dir)
		if abs, err := filepath.Abs(dir); err == nil {
			dir = abs
		}
		problem := ""
		switch {
		case insideProgramFiles(dir):
			problem = "Please pick a folder outside Program Files. Windows does not let games write there, so your saves would go missing."
		default:
			if err := os.MkdirAll(dir, 0o755); err != nil {
				problem = "I cannot make that folder (" + err.Error() + ")."
			}
		}
		if problem == "" {
			return dir
		}
		if given != "" {
			fail(problem)
		}
		fmt.Println("  " + problem)
	}
}

func chooseGame(kind int, given string, found []*Game) *Game {
	name := gameName(kind)
	check := func(dir string) (*Game, string) {
		g, problem := CheckGame(expandHome(strings.Trim(dir, `"`)))
		if problem == "" && g.Kind != kind {
			problem = "That is " + gameName(g.Kind) + ", not " + name + "."
		}
		return g, problem
	}
	if given != "" {
		g, problem := check(given)
		if problem != "" {
			fail(name + " folder " + given + ": " + problem)
		}
		fmt.Printf("  %s: %s\n", name, g.Dir)
		return g
	}
	if len(found) == 1 {
		fmt.Printf("  Found %s (%s) in %s\n", name, found[0].Where, found[0].Dir)
		if yes("  Use this one?", true) {
			return found[0]
		}
	} else if len(found) > 1 {
		fmt.Printf("  Found %s in more than one place:\n", name)
		for i, g := range found {
			fmt.Printf("    %d. %s (%s)\n", i+1, g.Dir, g.Where)
		}
		for {
			a := ask("  Which one? Type its number, or a folder", "1")
			if n, err := strconv.Atoi(a); err == nil {
				if n >= 1 && n <= len(found) {
					return found[n-1]
				}
				fmt.Println("  There is no number", n, "in the list.")
				continue
			}
			g, problem := check(a)
			if problem == "" {
				return g
			}
			fmt.Println("  " + problem)
		}
	} else {
		fmt.Printf("  I could not find %s on this computer.\n", name)
	}
	for {
		a := ask("  Type the folder where "+name+" is installed (the one with master.dat in it)", "")
		g, problem := check(a)
		if problem == "" {
			return g
		}
		fmt.Println("  " + problem)
	}
}

func writeReport(root string, fo1, fo2 *Game, o *Outcome) string {
	path := filepath.Join(root, "fallout-classic-setup.log")
	var b strings.Builder
	fmt.Fprintf(&b, "Fallout Classic %s setup\nFallout: %s\nFallout 2: %s\n\n", Version, fo1.Dir, fo2.Dir)
	fmt.Fprintf(&b, "%s taken from your games.\n", files(o.Written))
	if len(o.Mismatched) > 0 {
		fmt.Fprintf(&b, "\n%s differ from the ones Fallout Classic was made with:\n", files(len(o.Mismatched)))
		for _, e := range o.Mismatched {
			fmt.Fprintf(&b, "  %s  (from %s %s, for %s)\n", e.Target, e.Game, e.Source, purpose(e.Target))
		}
	}
	if len(o.Missing) > 0 {
		fmt.Fprintf(&b, "\n%s not found in your games:\n", files(len(o.Missing)))
		for _, e := range o.Missing {
			fmt.Fprintf(&b, "  %s  (%s %s, for %s)\n", e.Target, e.Game, e.Source, purpose(e.Target))
		}
	}
	if err := os.WriteFile(path, []byte(b.String()), 0o644); err != nil {
		return ""
	}
	return path
}

func offerCleanup(downloads string, p *Payload) {
	var have []string
	var size int64
	for _, part := range p.Parts {
		path := filepath.Join(downloads, part.Name)
		if st, err := os.Stat(path); err == nil {
			have = append(have, path)
			size += st.Size()
		}
	}
	if len(have) == 0 {
		return
	}
	fmt.Println()
	if !yes(fmt.Sprintf("The downloaded parts take %s in %s. Delete them now?", mb(size), downloads), true) {
		return
	}
	for _, path := range have {
		os.Remove(path)
	}
	os.Remove(filepath.Join(downloads, "payload.json"))
	os.Remove(filepath.Join(downloads, manifestName))
	os.Remove(downloads) // only goes if it is now empty
}

// files says "1 file" or "n files".
func files(n int) string {
	if n == 1 {
		return "1 file"
	}
	return strconv.Itoa(n) + " files"
}

// byPurpose counts entries by the part of the collection they are for, in name order.
func byPurpose(entries []Entry) ([]string, map[string]int) {
	count := map[string]int{}
	for _, e := range entries {
		count[purpose(e.Target)]++
	}
	names := make([]string, 0, len(count))
	for name := range count {
		names = append(names, name)
	}
	sort.Strings(names)
	return names, count
}

func summary(root string, o *Outcome, logPath string) {
	fmt.Println()
	fmt.Println("Fallout Classic is installed in " + root)
	fmt.Printf("%s came from your own Fallout and Fallout 2.\n", files(o.Written))
	if len(o.Mismatched) > 0 {
		fmt.Printf("\n%s from your games did not match the ones Fallout Classic was made with.\n", files(len(o.Mismatched)))
		fmt.Println("Other releases of the games differ a little, and this is usually harmless.")
		fmt.Println("They were installed anyway.")
		names, count := byPurpose(o.Mismatched)
		for _, name := range names {
			fmt.Printf("  %s: %s\n", name, files(count[name]))
		}
		for _, e := range o.Mismatched {
			if isCoreDataFile(e) {
				fmt.Printf("\n  Warning: your Fallout 2 %s is not the one from Fallout 2 version 1.02.\n", e.Source)
				fmt.Println("  The Restoration Project and the chapters built on Fallout 2 expect the 1.02")
				fmt.Println("  data and may misbehave with another version.")
			}
		}
	}
	if len(o.Missing) > 0 {
		fmt.Printf("\n%s could not be found in your games, so these parts may not work fully:\n", files(len(o.Missing)))
		names, count := byPurpose(o.Missing)
		for _, name := range names {
			fmt.Printf("  %s: %s missing\n", name, files(count[name]))
		}
	}
	if logPath != "" && (len(o.Mismatched) > 0 || len(o.Missing) > 0) {
		fmt.Println("\nThe full list is in " + logPath)
	}
	if runtime.GOOS == "android" {
		fmt.Println("\nTo play, start Fallout Classic from its icon.")
		return
	}
	fmt.Println("\nTo play, start \"Fallout Classic.exe\" in that folder.")
	if runtime.GOOS != "windows" {
		fmt.Println("On Linux or Steam Deck, add it to Steam as a non-Steam game and run it with")
		fmt.Println("Proton, or start it with Wine.")
	}
	fmt.Println("Read " + filepath.Join(root, "README.txt") + " for the chapters and how to set things up.")
}
