#ifndef FALLOUT_SFALL_KB_HELPERS_H_
#define FALLOUT_SFALL_KB_HELPERS_H_

namespace fallout {

// Returns `true` if given key is pressed.
bool sfall_kb_is_key_pressed(int key);

// Simulates pressing `key`.
void sfall_kb_press_key(int key);

// Types `key` with `modifierKey` held, as the player would: scripts' key
// hooks and the game see both keys.
void sfall_kb_type_key_combination(int modifierKey, int key);

// Runs scripts' key hook for `key` without a key event.
void sfall_kb_run_key_hook(int key, bool pressed);

// Returns `true` when the next matching SDL key event was injected by `tap_key`.
bool sfall_kb_consume_synthetic_key_event(int sdlScanCode, bool pressed);

// Clears queued synthetic `tap_key` markers after SDL key events are discarded.
void sfall_kb_clear_synthetic_key_events();

// Returns -1 when scripts did not override the key. Otherwise returns the
// replacement SDL scancode, or SDL_SCANCODE_UNKNOWN to swallow the event.
int sfall_kb_handle_key_pressed(int sdlScanCode, bool pressed);

} // namespace fallout

#endif /* FALLOUT_SFALL_KB_HELPERS_H_ */
