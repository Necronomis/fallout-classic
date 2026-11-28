package main

import _ "embed"

// The release's part list and the list of files taken from the player's
// games. build.sh copies both from the packed release into manifest/ before
// building, so each installer carries the hashes of its own release.

//go:embed manifest/payload.json
var embeddedPayload []byte

//go:embed manifest/from_your_games.json
var embeddedManifest []byte
