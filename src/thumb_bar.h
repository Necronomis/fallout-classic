#ifndef FALLOUT_THUMB_BAR_H_
#define FALLOUT_THUMB_BAR_H_

#include <SDL.h>

namespace fallout {

// Draws the thumb bar and the trackpad hint over the presented picture.
void thumbBarRender(SDL_Renderer* renderer);
void thumbBarRendererReset();

// Takes a finger that comes down on one of the bar's buttons, and that
// finger's later events. Returns true for the events it takes.
bool thumbBarHandleFingerEvent(const SDL_Event* event);

} // namespace fallout

#endif /* FALLOUT_THUMB_BAR_H_ */
