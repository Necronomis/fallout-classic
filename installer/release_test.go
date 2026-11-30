package main

import "testing"

func TestReleaseURL(t *testing.T) {
	payload, err := NewFetcher("", nil).LoadPayload()
	if err != nil {
		t.Fatal(err)
	}
	base := payload.Parts[0]
	update := payload.Parts[len(payload.Parts)-1]
	for _, tt := range []struct {
		part Part
		want string
	}{
		{base, "https://github.com/Necronomis/fallout-classic/releases/download/2026.11.28.1/fallout-classic-2026.11.28.1-part01.zip"},
		{update, "https://github.com/Necronomis/fallout-classic/releases/download/2026.11.30.1/fallout-classic-2026.11.30.1-windows-x64-update.zip"},
	} {
		if got := releaseURL(tt.part.Release, tt.part.Name); got != tt.want {
			t.Errorf("%s: got %s, want %s", tt.part.Name, got, tt.want)
		}
	}
}
