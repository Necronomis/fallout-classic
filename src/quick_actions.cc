#include "quick_actions.h"

#include <SDL.h>

#include "combat.h"
#include "controller.h"
#include "win32.h"
#include "debug.h"
#include "game.h"
#include "game_movie.h"
#include "input.h"
#include "interface.h"
#include "item.h"
#include "kb.h"
#include "obj_types.h"
#include "platform_compat.h"
#include "sfall_global_vars.h"
#include "sfall_ini.h"
#include "sfall_kb_helpers.h"
#include "window_manager.h"

namespace fallout {

// DirectInput codes of EcCo's crafting hotkey, hotkey=29+46 (Ctrl+C) in
// every chapter's config/pbs_craft.ini.
#define CRAFTING_HOTKEY_MODIFIER 29
#define CRAFTING_HOTKEY 46

// gl_highlighting's [Highlighting] options in mods/sfall-mods.ini.
#define HIGHLIGHTING_KEY "mods\\sfall-mods.ini|Highlighting|Key"
#define HIGHLIGHTING_ALWAYS_ON "mods\\sfall-mods.ini|Highlighting|AlwaysOn"

// The sfall global that pauses gl_highlighting's AlwaysOn outlines.
#define HIGHLIGHTING_OFF_GLOBAL "FC_HLOFF"

struct QuickActionDescription {
    const char* name;
    const char* label;
};

static const QuickActionDescription kQuickActions[QUICK_ACTION_COUNT] = {
    { "none", "" },
    { "left_click", "CLICK" },
    { "right_click", "MODE" },
    { "menu", "MENU" },
    { "pipboy", "PIPBOY" },
    { "inventory", "INV" },
    { "character", "CHA" },
    { "map", "MAP" },
    { "crafting", "CRAFT" },
    { "skilldex", "SKILLS" },
    { "end_turn", "TURN" },
    { "end_combat", "COMBAT" },
    { "reload", "RELOAD" },
    { "swap_hands", "HANDS" },
    { "sneak", "SNEAK" },
    { "lockpick", "LOCKPICK" },
    { "steal", "STEAL" },
    { "traps", "TRAPS" },
    { "first_aid", "FIRST AID" },
    { "doctor", "DOCTOR" },
    { "science", "SCIENCE" },
    { "repair", "REPAIR" },
    { "quicksave", "SAVE" },
    { "quickload", "LOAD" },
    { "highlight", "LIGHT" },
    { "center", "CENTER" },
    { "radial_up", "" },
    { "radial_down", "" },
    { "radial_left", "" },
    { "radial_right", "" },
};

// The player's highlight toggle. With AlwaysOn the outlines show unless it
// is paused; without, the toggle holds the highlight key.
static bool gHighlightConfigRead = false;
static int gHighlightKey = 0;
static bool gHighlightAlwaysOn = false;
static bool gHighlightToggled = false;
static bool gHighlightKeyHeld = false;

const char* quickActionGetName(QuickAction action)
{
    return action >= 0 && action < QUICK_ACTION_COUNT ? kQuickActions[action].name : "none";
}

const char* quickActionGetLabel(QuickAction action)
{
    return action >= 0 && action < QUICK_ACTION_COUNT ? kQuickActions[action].label : "";
}

QuickAction quickActionFromName(const char* name)
{
    for (int index = 0; index < QUICK_ACTION_COUNT; index++) {
        if (compat_stricmp(name, kQuickActions[index].name) == 0) {
            return static_cast<QuickAction>(index);
        }
    }
    return QUICK_ACTION_NONE;
}

bool quickActionsMapIsShown()
{
    if (!gGameLoaded || gameMovieIsPlaying() || gInterfaceBarWindow == -1 || interfaceBarIsHidden()) {
        return false;
    }

    return (GameMode::getCurrentGameMode() & ~(GameMode::kCombat | GameMode::kPlayerTurn)) == 0;
}

static bool quickActionsIsPlayerTurn()
{
    return isInCombat() && GameMode::isInGameMode(GameMode::kPlayerTurn);
}

static void highlightReadConfig()
{
    if (gHighlightConfigRead) {
        return;
    }

    gHighlightConfigRead = true;

    int value;
    if (sfall_ini_get_int(HIGHLIGHTING_KEY, &value)) {
        gHighlightKey = value;
    }
    if (sfall_ini_get_int(HIGHLIGHTING_ALWAYS_ON, &value)) {
        gHighlightAlwaysOn = value != 0;
    }
}

static bool highlightEnabled()
{
    bool held = gProgramIsActive && controllerHighlightHeld();
#if __ANDROID__
    if (controllerIsConnected()) {
        return held;
    }
#endif
    return held || (gHighlightAlwaysOn != gHighlightToggled);
}

bool quickActionsHighlightIsOn()
{
    highlightReadConfig();
    return highlightEnabled();
}

void quickActionsReset()
{
    gHighlightConfigRead = false;
    gHighlightKey = 0;
    gHighlightAlwaysOn = false;
    gHighlightToggled = false;
    gHighlightKeyHeld = false;
}

void quickActionsCombatTurnChanged()
{
    // The highlighting script removes outlines in its combat-turn hook.
    gHighlightKeyHeld = false;
}

void quickActionsTick()
{
    if (!gGameLoaded) {
        gHighlightKeyHeld = false;
        return;
    }

    highlightReadConfig();
    bool enabled = highlightEnabled();
    if (gHighlightAlwaysOn) {
        int paused = 0;
        sfall_gl_vars_fetch(HIGHLIGHTING_OFF_GLOBAL, paused);
        if ((paused == 0) != enabled) {
            sfall_gl_vars_store(HIGHLIGHTING_OFF_GLOBAL, enabled ? 0 : 1);
        }
    }
    if (gHighlightKey != 0) {
        bool useKey = !gHighlightAlwaysOn ? enabled : isInCombat() && gProgramIsActive && controllerHighlightHeld();
        bool held = useKey && quickActionsMapIsShown();
        if (held != gHighlightKeyHeld) {
            sfall_kb_run_key_hook(gHighlightKey, held);
            gHighlightKeyHeld = held;
        }
    }
}

static void highlightToggle()
{
    highlightReadConfig();
    gHighlightToggled = !gHighlightToggled;
    quickActionsTick();
    debugPrint("Highlight: %s\n", quickActionsHighlightIsOn() ? "on" : "off");
}

static bool reloadIsAvailable()
{
    Object* item;
    if (interfaceGetActiveItem(&item) == -1 || item == nullptr) {
        return false;
    }

    if (itemGetType(item) != ITEM_TYPE_WEAPON) {
        return true;
    }

    int capacity = ammoGetCapacity(item);
    return capacity > 0 && ammoGetQuantity(item) < capacity;
}

bool quickActionIsAvailable(QuickAction action)
{
    switch (action) {
    case QUICK_ACTION_END_TURN:
    case QUICK_ACTION_END_COMBAT:
        return quickActionsIsPlayerTurn();
    case QUICK_ACTION_RELOAD:
        return quickActionsMapIsShown() && reloadIsAvailable();
    case QUICK_ACTION_HIGHLIGHT:
        highlightReadConfig();
        return quickActionsMapIsShown() && (gHighlightAlwaysOn || gHighlightKey != 0);
    case QUICK_ACTION_NONE:
    case QUICK_ACTION_LEFT_CLICK:
    case QUICK_ACTION_RIGHT_CLICK:
    case QUICK_ACTION_RADIAL_UP:
    case QUICK_ACTION_RADIAL_DOWN:
    case QUICK_ACTION_RADIAL_LEFT:
    case QUICK_ACTION_RADIAL_RIGHT:
        return false;
    case QUICK_ACTION_MENU:
        return true;
    case QUICK_ACTION_INVENTORY:
        return quickActionsMapIsShown() || (GameMode::getCurrentGameMode() & GameMode::kInventory) != 0;
    default:
        return quickActionsMapIsShown();
    }
}

void quickActionRun(QuickAction action)
{
    if (inputIsCombatAnimation()) {
        return;
    }

    debugPrint("Quick action: %s\n", quickActionGetName(action));

    switch (action) {
    case QUICK_ACTION_MENU:
        enqueueInputEvent(KEY_ESCAPE);
        break;
    case QUICK_ACTION_PIPBOY:
        enqueueInputEvent(KEY_LOWERCASE_P);
        break;
    case QUICK_ACTION_INVENTORY:
        enqueueInputEvent(KEY_LOWERCASE_I);
        break;
    case QUICK_ACTION_CHARACTER:
        enqueueInputEvent(KEY_LOWERCASE_C);
        break;
    case QUICK_ACTION_MAP:
        enqueueInputEvent(KEY_TAB);
        break;
    case QUICK_ACTION_CRAFTING:
        sfall_kb_type_key_combination(CRAFTING_HOTKEY_MODIFIER, CRAFTING_HOTKEY);
        break;
    case QUICK_ACTION_SKILLDEX:
        enqueueInputEvent(KEY_LOWERCASE_S);
        break;
    case QUICK_ACTION_END_TURN:
        enqueueInputEvent(KEY_SPACE);
        break;
    case QUICK_ACTION_END_COMBAT:
        enqueueInputEvent(KEY_RETURN);
        break;
    case QUICK_ACTION_RELOAD:
        // As sfall's ReloadWeaponKey, on the map only.
        if (quickActionsMapIsShown()) {
            interfaceReloadActiveItem();
        }
        break;
    case QUICK_ACTION_SWAP_HANDS:
        enqueueInputEvent(KEY_LOWERCASE_B);
        break;
    case QUICK_ACTION_SNEAK:
        enqueueInputEvent(KEY_1);
        break;
    case QUICK_ACTION_LOCKPICK:
        enqueueInputEvent(KEY_2);
        break;
    case QUICK_ACTION_STEAL:
        enqueueInputEvent(KEY_3);
        break;
    case QUICK_ACTION_TRAPS:
        enqueueInputEvent(KEY_4);
        break;
    case QUICK_ACTION_FIRST_AID:
        enqueueInputEvent(KEY_5);
        break;
    case QUICK_ACTION_DOCTOR:
        enqueueInputEvent(KEY_6);
        break;
    case QUICK_ACTION_SCIENCE:
        enqueueInputEvent(KEY_7);
        break;
    case QUICK_ACTION_REPAIR:
        enqueueInputEvent(KEY_8);
        break;
    case QUICK_ACTION_QUICKSAVE:
        enqueueInputEvent(KEY_F6);
        break;
    case QUICK_ACTION_QUICKLOAD:
        enqueueInputEvent(KEY_F7);
        break;
    case QUICK_ACTION_HIGHLIGHT:
        if (quickActionsMapIsShown()) {
            highlightToggle();
        }
        break;
    case QUICK_ACTION_CENTER:
        enqueueInputEvent(KEY_HOME);
        break;
    default:
        break;
    }
}

} // namespace fallout
