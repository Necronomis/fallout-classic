# Fallout Classic handoff

Paused after the 2026-11-29 playtest. The laptop test install received the updated
collection executable and the Fallout 2 EcCo AI script. Android test build
2026.11.29.5 includes both fixes and installs the corrected script into the
Fallout 2 chapter's data directory on startup when there is no loose override.

For Windows packaging, copy
`os/android/app/src/main/assets/gl_pbs_ai.int` into
`Fallout 2/data/scripts/gl_pbs_ai.int`. To regenerate it, apply
[ecco-called-shot.patch](ecco-called-shot.patch) with `patch -p1` at the
`scripts_src` root of EcCo 1.0.1, then compile from `_pbs_main` in the EcCo
source tree with the sfall and RPU include headers. The command is
`sslc -q -l -O2 -p -s -n gl_pbs_ai.ssl -o gl_pbs_ai.int`. The same command on
the original source reproduced the shipped EcCo 1.0.1 bytecode exactly.

## Lessons

- A chapter switch changes the data root. Clear caches keyed by relative paths
  and recompute derived settings, including false values. Opening Nevada first
  exposed cached menu art in all six chapters. Switching from auto-quicksave on
  to off exposed a stale flag that silently overwrote a scratch slot. Capture
  each menu and compare the occupied slot hash after the first F6.
- Exercise real teardown and startup twice with different chapter data.
  Font registration, player prototype state, party length and a freed
  world-map pointer survived shutdown. Hold the game process and window IDs
  constant across the check.
- Blocking drag and animation loops need to pump SDL. The old automap drag
  waited for a controller release it could not receive. During NPC animations,
  poll movement and camera controls while withholding gameplay actions.
  Software cursor warps must repaint their old rectangle. Deliver equivalent
  physical, controller and touch clicks to script hooks once.
- For combat regressions, trace the base chance, hook return and actual roll.
  Downtown Klamath's Duntons had 45% and 36% before the EcCo called-shot hook
  overwrote both with zero. Recomputing the fallback chance restored the rolls
  and landed hits without changing their protos or weapon damage.
- Force a write failure when testing save feedback. A successful preview
  snapshot had masked a failed save. Verify the actual save and error dialog.
  Validate installer manifests and space before removing the legacy data.

## Verification and open checks

Linux tests exercised all six chapter menus in one process and window, saves in
separate Fallout 2 and Sonora slots, Fallout 2 reload after switching back,
missing-archive recovery, forced quicksave failure and the Dunton fight.
Controller traces covered combat highlighting, cursor movement and camera pan
during NPC animations, and the belt's Fix-Boy opened with a controller click.
AI fixtures covered flanking, companion retargeting and healing. Twenty-four
sampled routes matched across the path reconstruction change.

The Windows build was delivered for human testing. Android emulator testing
covered in-place switching, direct title taps, virtual R2 and the EcCo
script installation on upgrade. Full gameplay in all six chapters, a separate
bodyguard trace and a conclusive cover-specific playtest remain open.
