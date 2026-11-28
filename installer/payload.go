package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"time"
)

type Part struct {
	Name   string `json:"name"`
	Size   int64  `json:"size"`
	Sha256 string `json:"sha256"`
	Files  int    `json:"files"`
}

type Payload struct {
	Version string `json:"version"`
	Parts   []Part `json:"parts"`
}

// Fetcher finds the release files on disk or downloads them into Downloads.
type Fetcher struct {
	Downloads string   // the install folder's downloads, where downloads go
	LookIn    []string // other folders the player may have put parts in
	client    *http.Client
}

func NewFetcher(downloads string, lookIn []string) *Fetcher {
	return &Fetcher{
		Downloads: downloads,
		LookIn:    lookIn,
		client: &http.Client{Transport: &http.Transport{
			Proxy:                 http.ProxyFromEnvironment,
			ResponseHeaderTimeout: time.Minute,
			TLSHandshakeTimeout:   30 * time.Second,
		}},
	}
}

func (f *Fetcher) local(name string) []string {
	var out []string
	for _, d := range append([]string{f.Downloads}, f.LookIn...) {
		p := filepath.Join(d, name)
		if st, err := os.Stat(p); err == nil && st.Mode().IsRegular() {
			out = append(out, p)
		}
	}
	return out
}

// LoadPayload reads payload.json for this version, from disk or the release.
func (f *Fetcher) LoadPayload() (*Payload, error) {
	for _, p := range f.local("payload.json") {
		var pl Payload
		if b, err := os.ReadFile(p); err == nil && json.Unmarshal(b, &pl) == nil && pl.Version == Version && len(pl.Parts) > 0 {
			return &pl, nil
		}
	}
	b, err := f.small("payload.json")
	if err != nil {
		return nil, err
	}
	var pl Payload
	if err := json.Unmarshal(b, &pl); err != nil || len(pl.Parts) == 0 {
		return nil, fmt.Errorf("the release's payload.json is not readable")
	}
	if pl.Version != Version {
		return nil, fmt.Errorf("the release's payload.json is for version %s, this installer is for %s", pl.Version, Version)
	}
	return &pl, nil
}

// LoadManifest reads from_your_games.json, from disk or the release.
func (f *Fetcher) LoadManifest() (*Manifest, error) {
	for _, p := range f.local(manifestName) {
		if m, err := readManifest(p); err == nil {
			return m, nil
		}
	}
	if _, err := f.small(manifestName); err != nil {
		return nil, err
	}
	return readManifest(filepath.Join(f.Downloads, manifestName))
}

// small downloads one small release file into Downloads, replacing any copy there.
func (f *Fetcher) small(name string) ([]byte, error) {
	dst := filepath.Join(f.Downloads, name)
	os.Remove(dst)
	if err := f.download(releaseURL(name), dst, -1, false); err != nil {
		return nil, err
	}
	return os.ReadFile(dst)
}

// Part returns the path of a checked copy of part p, downloading it (or the
// rest of it) when no good copy is on disk.
func (f *Fetcher) Part(i int, n int, p Part) (string, error) {
	label := fmt.Sprintf("Part %d of %d", i, n)
	dl := filepath.Join(f.Downloads, p.Name)
	for _, path := range f.local(p.Name) {
		st, _ := os.Stat(path)
		if st.Size() != p.Size {
			continue
		}
		fmt.Printf("  %s: checking the copy in %s ...\n", label, filepath.Dir(path))
		if ok, err := checkSha(path, p.Sha256); err == nil && ok {
			return path, nil
		}
		fmt.Printf("  %s: that copy is damaged.\n", label)
		if path == dl {
			os.Remove(dl)
		}
	}
	for attempt := 1; ; attempt++ {
		if st, err := os.Stat(dl); err == nil && st.Size() > p.Size {
			os.Remove(dl)
		}
		if st, err := os.Stat(dl); err == nil && st.Size() > 0 && st.Size() < p.Size {
			fmt.Printf("  %s: carrying on with the download that stopped at %s.\n", label, mb(st.Size()))
		} else {
			fmt.Printf("  %s: downloading %s.\n", label, mb(p.Size))
		}
		err := f.download(releaseURL(p.Name), dl, p.Size, true)
		if err == nil {
			fmt.Printf("  %s: checking it ...\n", label)
			ok, cerr := checkSha(dl, p.Sha256)
			switch {
			case cerr != nil:
				err = cerr
			case ok:
				return dl, nil
			default:
				os.Remove(dl)
				err = errDamaged
			}
		}
		if attempt == 3 {
			return "", fmt.Errorf("%s could not be downloaded (%v). Run the installer again later: it carries on from where it stopped", label, err)
		}
		if err == errDamaged {
			fmt.Printf("  %s: the download came out damaged, so I am fetching it again.\n", label)
			continue
		}
		fmt.Printf("  %s: %v. Trying again in 5 seconds.\n", label, err)
		time.Sleep(5 * time.Second)
	}
}

var errDamaged = errors.New("the downloaded file did not match the release")

// download fetches url into dst, carrying on from the bytes already in dst.
// want is the expected full size, or -1 when unknown.
func (f *Fetcher) download(url, dst string, want int64, progress bool) error {
	if err := os.MkdirAll(filepath.Dir(dst), 0o755); err != nil {
		return err
	}
	out, err := os.OpenFile(dst, os.O_CREATE|os.O_WRONLY, 0o644)
	if err != nil {
		return err
	}
	defer out.Close()
	have, err := out.Seek(0, io.SeekEnd)
	if err != nil {
		return err
	}
	if want >= 0 && have == want {
		return nil
	}

	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	req, err := http.NewRequestWithContext(ctx, "GET", url, nil)
	if err != nil {
		return err
	}
	req.Header.Set("User-Agent", "fallout-classic-setup/"+Version)
	if have > 0 {
		req.Header.Set("Range", fmt.Sprintf("bytes=%d-", have))
	}
	resp, err := f.client.Do(req)
	if err != nil {
		return fmt.Errorf("could not reach the download (%v)", err)
	}
	defer resp.Body.Close()
	switch resp.StatusCode {
	case http.StatusPartialContent:
	case http.StatusOK:
		if have > 0 { // the server ignored the range: start over
			fmt.Println("    The server cannot carry on a download, so this part starts again from the beginning.")
			if err := out.Truncate(0); err != nil {
				return err
			}
			if _, err := out.Seek(0, io.SeekStart); err != nil {
				return err
			}
			have = 0
		}
	case http.StatusRequestedRangeNotSatisfiable:
		out.Truncate(0)
		return errors.New("the partial download did not fit the release, so it was thrown away")
	default:
		return fmt.Errorf("could not download %s (the server said %s). Check your internet connection and try again; "+
			"or download the files from the release page yourself and put them beside the installer", url, resp.Status)
	}

	// A connection that goes quiet for a minute is given up on (and resumed).
	stall := time.AfterFunc(time.Minute, cancel)
	defer stall.Stop()
	w := &progressWriter{done: have, total: want, start: time.Now(), from: have, show: progress}
	buf := make([]byte, 256<<10)
	for {
		n, rerr := resp.Body.Read(buf)
		if n > 0 {
			stall.Reset(time.Minute)
			if _, err := out.Write(buf[:n]); err != nil {
				return err
			}
			w.add(int64(n))
		}
		if rerr == io.EOF {
			break
		}
		if rerr != nil {
			w.end()
			if ctx.Err() != nil {
				return errors.New("the download stalled")
			}
			return fmt.Errorf("the download broke off (%v)", rerr)
		}
	}
	w.end()
	if want >= 0 && w.done != want {
		return fmt.Errorf("the download ended early, at %s of %s", mb(w.done), mb(want))
	}
	return nil
}

type progressWriter struct {
	done, total, from int64
	start, last       time.Time
	show              bool
}

func (w *progressWriter) add(n int64) {
	w.done += n
	if !w.show || time.Since(w.last) < 500*time.Millisecond {
		return
	}
	w.last = time.Now()
	rate := float64(w.done-w.from) / time.Since(w.start).Seconds()
	if w.total > 0 {
		fmt.Printf("\r    %3d%%  %s of %s  %5.1f MB/s   ", w.done*100/w.total, mb(w.done), mb(w.total), rate/1e6)
	} else {
		fmt.Printf("\r    %s  %5.1f MB/s   ", mb(w.done), rate/1e6)
	}
}

func (w *progressWriter) end() {
	if w.show && !w.last.IsZero() {
		fmt.Println()
	}
}

func checkSha(path, want string) (bool, error) {
	f, err := os.Open(path)
	if err != nil {
		return false, err
	}
	defer f.Close()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return false, err
	}
	return hex.EncodeToString(h.Sum(nil)) == want, nil
}

func mb(n int64) string {
	if n >= 1e9 {
		return fmt.Sprintf("%.2f GB", float64(n)/1e9)
	}
	return fmt.Sprintf("%.0f MB", float64(n)/1e6)
}
