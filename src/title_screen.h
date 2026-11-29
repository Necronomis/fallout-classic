#ifndef FALLOUT_TITLE_SCREEN_H_
#define FALLOUT_TITLE_SCREEN_H_

namespace fallout {

// Fallout Classic title screen: lists the collection's chapters and hands over
// to the one the player picks. Returns when the player quits.
void titleScreenRun();
bool titleScreenHandleTap(int x, int y);

} // namespace fallout

#endif /* FALLOUT_TITLE_SCREEN_H_ */
