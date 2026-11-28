package main

// When the disk cannot hold every part and the unpacked game together (a
// phone, usually), each part is unpacked as soon as it is here and the copy
// in downloads is deleted at once. downloads/unpacked.txt names the parts
// already unpacked, so a run that stops carries on without fetching them
// again; it goes once the install is complete.

import (
	"bufio"
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

// A part unpacks to about this much more than it takes (measured on the
// 2026.11.28 release: 7.99 GB of parts, 8.93 GB of files), with room to spare.
const unpackRatio = 1.2

const unpackedList = "unpacked.txt"

type spacePlan struct {
	oneAtATime bool
	free       int64 // -1 when the system does not say
	peak       int64 // the most free space the one-at-a-time install needs
}

func planSpace(root string, f *Fetcher, p *Payload) spacePlan {
	plan := spacePlan{free: freeSpace(root)}
	done := readUnpacked(f.Downloads)
	m, _ := f.LoadManifest()
	var games int64
	if m != nil {
		for _, e := range m.Entries {
			games += e.Size
		}
	}

	var keepAll, unpacked int64
	for _, part := range p.Parts {
		if done[part.Name] == part.Sha256 {
			continue
		}
		download := part.Size
		for _, path := range f.local(part.Name) {
			if st, err := os.Stat(path); err == nil && st.Size() == part.Size {
				download = 0
			} else if err == nil && filepath.Dir(path) == f.Downloads && st.Size() < part.Size {
				download = part.Size - st.Size()
			}
		}
		files := int64(float64(part.Size) * unpackRatio)
		keepAll += download + files
		if need := unpacked + download + files; need > plan.peak {
			plan.peak = need
		}
		unpacked += files
	}
	keepAll += games
	if unpacked+games > plan.peak {
		plan.peak = unpacked + games
	}
	plan.oneAtATime = plan.free >= 0 && plan.free < keepAll
	return plan
}

func unpackOneAtATime(f *Fetcher, p *Payload, root string) {
	done := readUnpacked(f.Downloads)
	for i, part := range p.Parts {
		label := fmt.Sprintf("Part %d of %d", i+1, len(p.Parts))
		if done[part.Name] == part.Sha256 {
			fmt.Printf("  %s: already unpacked.\n", label)
			continue
		}
		path, err := f.Part(i+1, len(p.Parts), part)
		if err != nil {
			fail(err.Error())
		}
		fmt.Printf("  %s: unpacking into %s ...\n", label, root)
		if _, err := extractZip(path, root); err != nil {
			fail(fmt.Sprintf("unpacking %s went wrong: %v. Run the installer again to retry.", filepath.Base(path), err))
		}
		if err := markUnpacked(f.Downloads, part); err != nil {
			fail(err.Error())
		}
		// Only this installer's own downloads: a copy the player put elsewhere is his.
		if filepath.Dir(path) == f.Downloads {
			os.Remove(path)
			fmt.Printf("  %s: deleted, now that it is unpacked.\n", label)
		}
	}
}

// finishUnpacked forgets the unpacked parts once the install is complete.
func finishUnpacked(downloads string) {
	os.Remove(filepath.Join(downloads, unpackedList))
	os.Remove(downloads) // only goes if it is now empty
}

func readUnpacked(downloads string) map[string]string {
	out := map[string]string{}
	fh, err := os.Open(filepath.Join(downloads, unpackedList))
	if err != nil {
		return out
	}
	defer fh.Close()
	sc := bufio.NewScanner(fh)
	for sc.Scan() {
		if name, sum, ok := strings.Cut(strings.TrimSpace(sc.Text()), " "); ok {
			out[name] = sum
		}
	}
	return out
}

func markUnpacked(downloads string, part Part) error {
	if err := os.MkdirAll(downloads, 0o755); err != nil {
		return err
	}
	fh, err := os.OpenFile(filepath.Join(downloads, unpackedList), os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0o644)
	if err != nil {
		return err
	}
	if _, err := fmt.Fprintf(fh, "%s %s\n", part.Name, part.Sha256); err != nil {
		fh.Close()
		return err
	}
	return fh.Close()
}
