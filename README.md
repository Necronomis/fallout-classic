# Fallout Classic

Fallout, Fallout 2 and four fan-made Fallout games, played from one title screen on one engine.
Every game plays the same way: the same interface, the same quality-of-life features, the same
combat AI, the same crafting and the same rules overhaul. What changes from game to game is the
game itself: its story, its art and its own rules.

| Chapter | When and where | Version |
|---|---|---|
| Fallout of Nevada | before Fallout 1, Nevada | Extended 2.0.3.4 |
| Fallout | 2161, Southern California | through Fallout Et Tu 2.0.3911 |
| Fallout: Sonora | 2167, Arizona and the Mexican border | English release 1.16.4 |
| Fallout 1.5: Resurrection | 2170, New Mexico | 1.5 |
| Olympus 2207 | 2207, Northern California | Fixed Edition in English 1.1 |
| Fallout 2 | 2241, Northern California | with the Restoration Project 2.4.34 |

## What you need

- **Fallout** and **Fallout 2**, installed, from Steam, GOG or the original discs. The installer
  takes the game files it needs from your own copies; none of them are in this download.
  A disc install must be the largest install option, so the game data is on the
  hard drive and not left on the CD.
- Windows 10 or 11, 64-bit. Linux and Steam Deck work through Proton or Wine; see below.
- About 12 GB of free space, and a download of about 9 GB.

## Installing

1. Download `fallout-classic-setup.exe` from the
   [latest release](https://github.com/Necronomis/fallout-classic/releases/latest).
2. Run it. It finds your Fallout and Fallout 2 (it looks in Steam and GOG first and asks if it
   can't find them), downloads the game parts, checks each one, and puts it all together.
   If the download is interrupted, run it again; it carries on where it stopped.
3. Start **Fallout Classic** from the desktop shortcut, or `Fallout Classic.exe` in the folder
   you installed to.

Don't install into Program Files: Windows blocks saves there.

If you would rather download the parts yourself (linked from the latest release), put them next to
`fallout-classic-setup.exe` before running it, and it uses them instead of downloading.

Saves from your existing Fallout or Fallout 2 won't load here: the Restoration Project and Et Tu
both need a new game. Your own installs are only read, never changed.

### Linux and Steam Deck

Download `fallout-classic-setup-linux` from the release, make it executable and run it.
It finds Steam libraries the same way. Then add `Fallout Classic.exe` to Steam as a non-Steam
game and run it with Proton.

On x86-64 Linux with glibc 2.38 or later and SDL2 installed, you can also extract the release's
`fallout-classic-<version>-linux-x64.tar.gz` into the installed game folder and run
`./fallout2-ce` from there. The archive works with a new or existing installation.

### Android

Download `fallout-classic-<version>-android.apk` from the release. Copy your `Fallout` and
`Fallout 2` folders (whole, from Steam's `steamapps\common` or GOG's install folder) into the
phone's Download folder, then install and open the app. It asks for access to all files (that is
how it reads the two folders), then for the two folders, and puts the game together on the phone
the same way the PC installer does. It needs about 11 GB free and downloads about 8 GB; parts
already in the Download folder are used instead. Keep the screen on while it works; if it stops,
press Install again and it carries on. Afterwards you can delete the two folders and any parts
from Download.

The app starts on the title screen, where you can tap a chapter row directly. In gameplay, touch
moves the cursor like a trackpad and a tap clicks. The buttons beside the picture provide quick
actions, and the phone's Back button is Escape. When a controller connects, the touch buttons
and automatic highlighting are paused. Touch trackpad input remains available.

## Playing

The title screen lists the chapters in story order. Pick one with the mouse, the arrow keys and
Enter, or the number keys 1 to 6. Choosing Exit on a chapter's own main menu brings you back to
the title screen. The collection switches chapter data in the same process and window.
The `README.txt` in the install folder describes what every chapter shares,
where saves live and where each game's options are.

### Controller

Plug in or pair a game controller and it works in every chapter; with none connected nothing
changes. Left stick moves the cursor, right stick pans the map, R1 or A clicks (hold to drag),
L1 or B right-clicks, Start is the menu, Select the Pip-Boy, X reloads, Y swaps hands and R3
centres the view on you. Hold L2 to slow the cursor and R2 to highlight. The cursor and camera
can still move during NPC combat animations. Hold a D-pad direction for a radial menu and pick with the right stick:
left for skills, right for inventory, character, Pip-Boy, map, crafting and Skilldex, up for
combat actions, down for quicksave, quickload and the highlight. Tap the direction to repeat the
last pick. The bindings are in `controller.ini` in each chapter's folder after the first time a
controller connects.

## Credits

Fallout and Fallout 2 by Interplay Productions and Black Isle Studios.

The engine is a fork of [Fallout 2 Community Edition](https://github.com/fallout2-ce/fallout2-ce)
by alexbatalov and the fallout2-ce community, with
[sfall](https://github.com/sfall-team/sfall)'s scripting by the sfall team. Fallout Classic's own
engine work was built with Cortex, on Claude Code.

Fan games: Fallout of Nevada and Fallout: Sonora by the Nevada Band (English releases by
Cambragol, sfall repacks by NovaRain); Fallout 1.5: Resurrection by the Resurrection team;
Olympus 2207 by Nebesa Games (Fixed Edition by Foxx, English text by Keyboard Gecko and
HogLord69).

Mods: [Fallout Et Tu](https://github.com/rotators/Fo1in2) by Rotators;
[Restoration Project and Unofficial Patch](https://github.com/BGforgeNet/Fallout2_Restoration_Project)
by BGforge, from killap's work; [EcCo](https://github.com/phobos2077/fo2_ecco) by phobos2077;
Talking Heads Addon and Companion Expansion by Goat_Boy; Talking Heads Actually Talk by
Black_Electric and its volunteer voice cast; the Inventory Filter by Mr.Stalin.

Voices: the games' original casts and THAT's volunteer cast; lines nobody had recorded were
voiced by Jay Rhyne, with voice changing by ElevenLabs.

Fallout Classic by Necro. The game's own Credits button on the title screen has the full list.

## Legal

Fallout Classic is a free, non-commercial fan project, presented as is, as fair use, with no
warranty. It contains none of the Fallout or Fallout 2 game files: you need your own copies.
Fallout is a trademark of Bethesda Softworks LLC. This project is not made, approved or endorsed
by Bethesda Softworks or Interplay. Every fan game and mod included belongs to its makers; if
you made one of them and want it handled differently, open an issue.

The engine source in this repository is a modified version of Fallout 2 Community Edition and is
under its [Sustainable Use License](LICENSE.md): free, non-commercial use and distribution only.
The changes from fallout2-ce are listed in this repository's history; fallout2-ce's own README is
in [docs/README-fallout2-ce.md](docs/README-fallout2-ce.md).

## Building from source

The engine builds like fallout2-ce (CMake, C++17):

    cmake -S . -B out/linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
    cmake --build out/linux --target fallout2-ce ce-dat-tool
    out/linux/ce-dat-tool create files/ce.dat out/ce.dat

Windows builds cross-compile with MinGW (`cmake/toolchain/`) or build with Visual Studio.
The installer is in [installer/](installer/) (Go 1.22: `go build`). The Android app is in
[os/android](os/android/) (Gradle, NDK r27, JDK 17); it carries the installer built for Android,
so give Gradle its folder: `./gradlew assembleRelease -PfcInstaller=<repo>/installer`.

What this fork adds to fallout2-ce: the collection title screen and chapter switching, the fan
games' engine rules (Nevada's, Sonora's, Resurrection's and Olympus's own exe changes), EcCo's
engine needs, the inventory filter, composed speech for talking heads, a tactical combat AI
([AI_TACTICS.md](AI_TACTICS.md)), and the sfall features those games use
([SFALL_COMPATIBILITY.md](SFALL_COMPATIBILITY.md)).

See [the collection handoff](docs/collection-handoff.md) for packaging notes and regression checks.
