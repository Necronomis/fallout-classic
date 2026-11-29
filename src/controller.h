#ifndef FALLOUT_CONTROLLER_H_
#define FALLOUT_CONTROLLER_H_

#include <SDL.h>

#include "mouse.h"

namespace fallout {

void controllerInit();
void controllerExit();

// Takes the controller's (and joysticks') SDL events.
void controllerHandleEvent(const SDL_Event* event);

// Runs once a frame from the event loop: the radial menu, the map's pan.
void controllerTick();

bool controllerIsConnected();
bool controllerHighlightHeld();

// The cursor's movement and the buttons the controller holds since the last
// call, in game pixels. False when no controller is open.
bool controllerGetMouse(int* dx, int* dy, MouseButtonEvent* buttons);

// Rumbles the controller if it is the one in use. False otherwise.
bool controllerRumble(float strength, unsigned int length);

} // namespace fallout

#endif /* FALLOUT_CONTROLLER_H_ */
