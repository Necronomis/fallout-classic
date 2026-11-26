# Unofficial patches in the Fallout Classic fork

Where a fan game's shipped engine did something its authors plainly did not mean, this fork does
what was meant. These are the places the fork is knowingly NOT what players of the original
releases got (owner's decision, 2026-11-24: ship every apparent feature working).

## Fallout of Nevada: sfall-E 4.3.0.2 combat AI (`src/combat_ai_smart.cc`)

Reference: sfall-Extended, Extended branch at 6652b703 (`Modules/SubModules/AI.*.cpp`).

- **Can the NPC hit its target from here.** `AI.FuncHelpers.cpp:167` has `|| ATKTYPE_LWEAPON_SECONDARY`,
  which is always true, and `:175` has `type--` where `-= 2` was meant. In the shipped DLL the
  check tests the wrong attack mode and passes for most single-mode guns whatever the range or
  cover. Here it tests the mode asked for.
- **Weapons the NPC cannot use.** `AI.Behavior.cpp:442` and `AI.Inventory.cpp:166-170` mix `&&` and
  `||` without brackets, letting an unusable weapon through. Here the weapon must be usable.
- **Picking the best weapon.** `AI.Inventory.cpp:217` runs its safety check on the previous pick and
  returns the last item's attack mode. Here it checks the item in hand and returns the chosen
  weapon's mode.
- **Ammo on the ground.** `AI.Inventory.cpp:390` counts ground ammo only when there is NO path to
  it. Here a path is required.
- **Friends stepping out of the way.** `AI.Behavior.cpp:997-1070` recurses without bound and marks
  critters with an object flag that is this engine's "do not save" flag and can be left set. Here
  it is a list, no flag, at most twelve rounds.
- **ReFindTargets.** `AI.cpp:684` skips the team check and can pick a critter of the NPC's own team.
  Here the team check applies.
- **Uninitialised values.** `findTarget` (`AI.Combat.cpp:638`) and `inCorpse` (`AI.Behavior.cpp:524`)
  are read before being set; here they start from the obvious value. The combat-turn flag toggle
  that could set the flee flag clears both flags instead.
- **Bad-shot check for a punch** looks at the right-hand item in the DLL; here at the weapon for
  the attack mode.

## Fallout 1.5: Resurrection

- **Ambient sounds.** The 1998 engine keeps the first six sounds of a map's `ambient_sfx` list and
  drops the rest; several Resurrection maps list seven or eight, with chances that add up to 100
  only when all are counted. Here a map keeps up to sixteen (`MAP_AMBIENT_SOUND_EFFECTS_CAPACITY`).

## Fallout of Nevada: the inventory filter (`src/inventory.cc`)

- **Built in (`ui.inventory_filter`).** Mr.Stalin's script hid items by moving them into a
  temporary container, and worked around that in places. Built in, a list only shows less, so:
  corpses and living critters get the same filter and the same second column as containers (the
  script only re-sorted their lists, with no column for the other side); the Drop All key follows
  the rule of the Drop All button (containers, corpses and the player's team; the script's key also
  emptied the inventory onto a stranger being pickpocketed, with no steal check).

## All chapters

- **Objects read after they are destroyed.** Scripts (and the engine's own use handler) read an
  object for a moment after destroying it; the 1998 engine got stale but intact memory. Here the
  last 2048 destroyed objects stay readable (`objectDeallocate`), which gives the same values
  without the crash a modern allocator can produce.
