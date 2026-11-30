package main

import "strings"

// The one place that names the release. Both are vars only so that a test
// build can point at a local server:
//
//	go build -ldflags "-X main.BaseURL=http://127.0.0.1:8000"
var (
	Version = "2026.11.29.6"
	BaseURL = "https://github.com/Necronomis/fallout-classic/releases/download"
)

// releaseURL is where one file of this release is downloaded from. On GitHub
// that is .../releases/download/<tag>/<file>, and the tag is the version.
func releaseURL(release, name string) string {
	if release == "" {
		release = Version
	}
	return strings.TrimRight(BaseURL, "/") + "/" + release + "/" + name
}
