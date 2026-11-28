#!/bin/sh
# Builds the installer for Windows and Linux into dist/. The release version
# and download address are in release.go.
set -e
cd "$(dirname "$0")"
mkdir -p dist manifest
# The packed release (pack.py's output folder) whose hashes this installer carries.
PAYLOAD=${PAYLOAD:-../work/payload}
cp "$PAYLOAD/payload.json" "$PAYLOAD/from_your_games.json" manifest/
export CGO_ENABLED=0
GOOS=windows GOARCH=amd64 go build -trimpath -ldflags "-s -w $LDFLAGS" -o dist/fallout-classic-setup.exe .
GOOS=linux GOARCH=amd64 go build -trimpath -ldflags "-s -w $LDFLAGS" -o dist/fallout-classic-setup .
ls -l dist
