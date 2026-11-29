#ifndef FALLOUT_QUICK_ACTIONS_H_
#define FALLOUT_QUICK_ACTIONS_H_

namespace fallout {

// Fallout Classic: what the thumb bar's buttons and the controller's buttons
// and radial slices do, by name.
enum QuickAction {
    QUICK_ACTION_NONE,
    QUICK_ACTION_LEFT_CLICK,
    QUICK_ACTION_RIGHT_CLICK,
    QUICK_ACTION_MENU,
    QUICK_ACTION_PIPBOY,
    QUICK_ACTION_INVENTORY,
    QUICK_ACTION_CHARACTER,
    QUICK_ACTION_MAP,
    QUICK_ACTION_CRAFTING,
    QUICK_ACTION_SKILLDEX,
    QUICK_ACTION_END_TURN,
    QUICK_ACTION_END_COMBAT,
    QUICK_ACTION_RELOAD,
    QUICK_ACTION_SWAP_HANDS,
    QUICK_ACTION_SNEAK,
    QUICK_ACTION_LOCKPICK,
    QUICK_ACTION_STEAL,
    QUICK_ACTION_TRAPS,
    QUICK_ACTION_FIRST_AID,
    QUICK_ACTION_DOCTOR,
    QUICK_ACTION_SCIENCE,
    QUICK_ACTION_REPAIR,
    QUICK_ACTION_QUICKSAVE,
    QUICK_ACTION_QUICKLOAD,
    QUICK_ACTION_HIGHLIGHT,
    QUICK_ACTION_CENTER,
    QUICK_ACTION_RADIAL_UP,
    QUICK_ACTION_RADIAL_DOWN,
    QUICK_ACTION_RADIAL_LEFT,
    QUICK_ACTION_RADIAL_RIGHT,
    QUICK_ACTION_COUNT,
};

const char* quickActionGetName(QuickAction action);
const char* quickActionGetLabel(QuickAction action);
QuickAction quickActionFromName(const char* name);

// True when the map is the screen (exploring or in combat), not a window
// over it, a movie or the world map.
bool quickActionsMapIsShown();

// True when the action would do something now.
bool quickActionIsAvailable(QuickAction action);

// Does the action. The clicks and radials are the controller's own and do
// nothing here.
void quickActionRun(QuickAction action);

// Whether the highlight toggle has the outlines showing.
bool quickActionsHighlightIsOn();

// Keeps the highlight toggle's choice once per frame.
void quickActionsTick();
void quickActionsCombatTurnChanged();
void quickActionsReset();

} // namespace fallout

#endif /* FALLOUT_QUICK_ACTIONS_H_ */
