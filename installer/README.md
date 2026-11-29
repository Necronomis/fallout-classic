# fallout-classic-setup

The Fallout Classic installer. It downloads the release parts (or uses ones already on disk),
unpacks them, and adds the files listed in `from_your_games.json` from the player's own Fallout
and Fallout 2, reading Fallout 1's MASTER.DAT itself.

Build: `./build.sh` (Go 1.22, no cgo) writes `dist/fallout-classic-setup.exe` (windows/amd64)
and `dist/fallout-classic-setup` (linux/amd64, static). The release version and download address
are in `release.go`. The build uses the checked-in manifests by default. Set `PAYLOAD` to
a directory containing replacement manifests. A test build can point elsewhere with
`LDFLAGS="-X main.BaseURL=http://127.0.0.1:8000" ./build.sh`.

Test: `go test .` (the MASTER.DAT and game-folder tests run only where `../work/games` exists).

Options, all optional: `-dir FOLDER`, `-fallout FOLDER`, `-fallout2 FOLDER`, `-parts FOLDER`
(where parts were downloaded by hand), `-yes` (take every default answer).

Parts are looked for in the install folder's `downloads`, beside the installer, in the current
folder and in `-parts`; downloads go to `downloads` and resume from where they stopped. A report
of files that differ from or are missing in the player's games goes to
`fallout-classic-setup.log` in the install folder.

| file | what |
|---|---|
| main.go | the steps and the questions |
| release.go | version and release URL |
| payload.go | payload.json, finding, downloading and checking parts |
| unzip.go | unpacking a part |
| games.go | from_your_games.json: copying and extracting the player's files |
| dat1.go | Fallout 1 DAT reader and LZSS decoder |
| vdf.go | Steam libraryfolders.vdf / appmanifest reader |
| detect*.go | finding the games (Steam, GOG, disc installs, usual folders) |
| paths.go | case- and slash-insensitive path matching, safe joins, Program Files check |
| shortcut_*.go | the Windows desktop shortcut |
