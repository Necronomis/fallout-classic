#include "touch.h"

#include <algorithm>
#include <stack>

#include "mouse.h"
#include "platform_compat.h"
#include "settings.h"
#include "svga.h"

namespace fallout {

#define TOUCH_PHASE_BEGAN 0
#define TOUCH_PHASE_MOVED 1
#define TOUCH_PHASE_ENDED 2

#define MAX_TOUCHES 10

#define TAP_MAXIMUM_DURATION 75
#define PAN_MINIMUM_MOVEMENT 4
#define LONG_PRESS_MINIMUM_DURATION 500

// Fallout Classic: how long a finger is held before it holds the button, in
// trackpad mode. The game itself opens the action menu 250 ms after the
// button goes down (BUTTON_REPEAT_TIME), so the menu opens 650 ms after the
// finger does.
#define TRACKPAD_LONG_PRESS_MINIMUM_DURATION 400

// Android's density-independent pixels per inch.
#define TRACKPAD_UNITS_PER_INCH 160.0f

struct TouchLocation {
    int x;
    int y;
};

struct Touch {
    bool used;
    SDL_FingerID fingerId;
    TouchLocation startLocation;
    Uint32 startTimestamp;
    TouchLocation currentLocation;
    Uint32 currentTimestamp;
    int phase;
};

static Touch touches[MAX_TOUCHES];
static Gesture currentGesture;
static std::stack<Gesture> gestureEventsQueue;

static bool gUseTouchscreenMode = false;
static bool gUsePanMode = false;

// Fallout Classic: a trackpad finger left the cursor where it is.
static bool gCursorSettled = false;

static int find_touch(SDL_FingerID fingerId)
{
    for (int index = 0; index < MAX_TOUCHES; index++) {
        if (touches[index].fingerId == fingerId) {
            return index;
        }
    }
    return -1;
}

static int find_unused_touch_index()
{
    for (int index = 0; index < MAX_TOUCHES; index++) {
        if (!touches[index].used) {
            return index;
        }
    }
    return -1;
}

static TouchLocation touch_get_start_location_centroid(int* indexes, int length)
{
    TouchLocation centroid;
    centroid.x = 0;
    centroid.y = 0;
    for (int index = 0; index < length; index++) {
        centroid.x += touches[indexes[index]].startLocation.x;
        centroid.y += touches[indexes[index]].startLocation.y;
    }
    centroid.x /= length;
    centroid.y /= length;
    return centroid;
}

static TouchLocation touch_get_current_location_centroid(int* indexes, int length)
{
    TouchLocation centroid;
    centroid.x = 0;
    centroid.y = 0;
    for (int index = 0; index < length; index++) {
        centroid.x += touches[indexes[index]].currentLocation.x;
        centroid.y += touches[indexes[index]].currentLocation.y;
    }
    centroid.x /= length;
    centroid.y /= length;
    return centroid;
}

// Fallout Classic: a finger's place in game pixels. The picture does not
// always fill the window (a display cutout's margin, the bars a scale that
// is not the window's shape leaves), so the window's point is mapped through
// the renderer's own scaling, not the window's size.
static TouchLocation touch_get_location(SDL_TouchFingerEvent* event)
{
    TouchLocation location;
    location.x = static_cast<int>(event->x * screenGetWidth());
    location.y = static_cast<int>(event->y * screenGetHeight());

    int windowWidth;
    int windowHeight;
    if (gSdlWindow != nullptr && gSdlRenderer != nullptr) {
        SDL_GetWindowSize(gSdlWindow, &windowWidth, &windowHeight);
        float x;
        float y;
        SDL_RenderWindowToLogical(gSdlRenderer, static_cast<int>(event->x * windowWidth), static_cast<int>(event->y * windowHeight), &x, &y);
        location.x = static_cast<int>(x);
        location.y = static_cast<int>(y);
    }

    return location;
}

void touch_handle_start(SDL_TouchFingerEvent* event)
{
    // On iOS `fingerId` is an address of underlying `UITouch` object. When
    // `touchesBegan` is called this object might be reused, but with
    // incresed `tapCount` (which is ignored in this implementation).
    int index = find_touch(event->fingerId);
    if (index == -1) {
        index = find_unused_touch_index();
    }

    if (index != -1) {
        Touch* touch = &(touches[index]);
        touch->used = true;
        touch->fingerId = event->fingerId;
        touch->startTimestamp = event->timestamp;
        touch->startLocation = touch_get_location(event);
        touch->currentTimestamp = touch->startTimestamp;
        touch->currentLocation = touch->startLocation;
        touch->phase = TOUCH_PHASE_BEGAN;
    }
}

void touch_handle_move(SDL_TouchFingerEvent* event)
{
    int index = find_touch(event->fingerId);
    if (index != -1) {
        Touch* touch = &(touches[index]);
        touch->currentTimestamp = event->timestamp;
        touch->currentLocation = touch_get_location(event);
        touch->phase = TOUCH_PHASE_MOVED;
    }
}

void touch_handle_end(SDL_TouchFingerEvent* event)
{
    int index = find_touch(event->fingerId);
    if (index != -1) {
        Touch* touch = &(touches[index]);
        touch->currentTimestamp = event->timestamp;
        touch->currentLocation = touch_get_location(event);
        touch->phase = TOUCH_PHASE_ENDED;
    }
}

void touch_process_gesture()
{
    Uint32 sequenceStartTimestamp = -1;
    int sequenceStartIndex = -1;

    // Find start of sequence (earliest touch).
    for (int index = 0; index < MAX_TOUCHES; index++) {
        if (touches[index].used) {
            if (sequenceStartTimestamp > touches[index].startTimestamp) {
                sequenceStartTimestamp = touches[index].startTimestamp;
                sequenceStartIndex = index;
            }
        }
    }

    if (sequenceStartIndex == -1) {
        return;
    }

    Uint32 sequenceEndTimestamp = -1;
    if (touches[sequenceStartIndex].phase == TOUCH_PHASE_ENDED) {
        sequenceEndTimestamp = touches[sequenceStartIndex].currentTimestamp;

        // Find end timestamp of sequence.
        for (int index = 0; index < MAX_TOUCHES; index++) {
            if (touches[index].used
                && touches[index].startTimestamp >= sequenceStartTimestamp
                && touches[index].startTimestamp <= sequenceEndTimestamp) {
                if (touches[index].phase == TOUCH_PHASE_ENDED) {
                    if (sequenceEndTimestamp < touches[index].currentTimestamp) {
                        sequenceEndTimestamp = touches[index].currentTimestamp;

                        // Start over since we can have fingers missed.
                        index = -1;
                    }
                } else {
                    // Sequence is current.
                    sequenceEndTimestamp = -1;
                    break;
                }
            }
        }
    }

    int active[MAX_TOUCHES];
    int activeCount = 0;

    int ended[MAX_TOUCHES];
    int endedCount = 0;

    // Split participating fingers into two buckets - active fingers (currently
    // on screen) and ended (lifted up).
    for (int index = 0; index < MAX_TOUCHES; index++) {
        if (touches[index].used
            && touches[index].currentTimestamp >= sequenceStartTimestamp
            && touches[index].currentTimestamp <= sequenceEndTimestamp) {
            if (touches[index].phase == TOUCH_PHASE_ENDED) {
                ended[endedCount++] = index;
            } else {
                active[activeCount++] = index;
            }

            // If this sequence is over, unmark participating finger as used.
            if (sequenceEndTimestamp != -1) {
                touches[index].used = false;
            }
        }
    }

    if (currentGesture.type == kPan || currentGesture.type == kLongPress) {
        if (currentGesture.state != kEnded) {
            // For continuous gestures we want number of fingers to remain the
            // same as it was when gesture was recognized.
            if (activeCount == currentGesture.numberOfTouches && endedCount == 0) {
                TouchLocation centroid = touch_get_current_location_centroid(active, activeCount);
                currentGesture.state = kChanged;
                currentGesture.x = centroid.x;
                currentGesture.y = centroid.y;
                gestureEventsQueue.push(currentGesture);
            } else {
                currentGesture.state = kEnded;
                gestureEventsQueue.push(currentGesture);
            }
        }

        // Reset continuous gesture if when current sequence is over.
        if (currentGesture.state == kEnded && sequenceEndTimestamp != -1) {
            currentGesture.type = kUnrecognized;
        }
    } else {
        if (activeCount == 0 && endedCount != 0) {
            // For taps we need all participating fingers to be both started
            // and ended simultaneously (within predefined threshold).
            Uint32 startEarliestTimestamp = -1;
            Uint32 startLatestTimestamp = 0;
            Uint32 endEarliestTimestamp = -1;
            Uint32 endLatestTimestamp = 0;

            for (int index = 0; index < endedCount; index++) {
                startEarliestTimestamp = std::min(startEarliestTimestamp, touches[ended[index]].startTimestamp);
                startLatestTimestamp = std::max(startLatestTimestamp, touches[ended[index]].startTimestamp);
                endEarliestTimestamp = std::min(endEarliestTimestamp, touches[ended[index]].currentTimestamp);
                endLatestTimestamp = std::max(endLatestTimestamp, touches[ended[index]].currentTimestamp);
            }

            if (startLatestTimestamp - startEarliestTimestamp <= TAP_MAXIMUM_DURATION
                && endLatestTimestamp - endEarliestTimestamp <= TAP_MAXIMUM_DURATION) {
                TouchLocation currentCentroid = touch_get_current_location_centroid(ended, endedCount);

                currentGesture.type = kTap;
                currentGesture.state = kEnded;
                currentGesture.numberOfTouches = endedCount;
                currentGesture.x = currentCentroid.x;
                currentGesture.y = currentCentroid.y;
                gestureEventsQueue.push(currentGesture);

                // Reset tap gesture immediately.
                currentGesture.type = kUnrecognized;
            }
        } else if (activeCount != 0 && endedCount == 0) {
            TouchLocation startCentroid = touch_get_start_location_centroid(active, activeCount);
            TouchLocation currentCentroid = touch_get_current_location_centroid(active, activeCount);

            // Disambiguate between pan and long press. Fallout Classic: in
            // trackpad mode a finger within the hold dead zone is still a
            // possible hold, and the hold comes sooner.
            bool trackpad = touch_is_trackpad_mode();
            float panMinimum = trackpad ? std::max(touch_get_hold_deadzone(), static_cast<float>(PAN_MINIMUM_MOVEMENT)) : PAN_MINIMUM_MOVEMENT;
            Uint32 longPressMinimum = trackpad ? TRACKPAD_LONG_PRESS_MINIMUM_DURATION : LONG_PRESS_MINIMUM_DURATION;
            int panX = currentCentroid.x - startCentroid.x;
            int panY = currentCentroid.y - startCentroid.y;
            if (abs(panX) >= panMinimum || abs(panY) >= panMinimum) {
                currentGesture.type = kPan;
                currentGesture.state = kBegan;
                currentGesture.numberOfTouches = activeCount;
                currentGesture.x = currentCentroid.x;
                currentGesture.y = currentCentroid.y;
                gestureEventsQueue.push(currentGesture);
            } else if (SDL_GetTicks() - touches[active[0]].startTimestamp >= longPressMinimum) {
                currentGesture.type = kLongPress;
                currentGesture.state = kBegan;
                currentGesture.numberOfTouches = activeCount;
                currentGesture.x = currentCentroid.x;
                currentGesture.y = currentCentroid.y;
                gestureEventsQueue.push(currentGesture);
            }

            if (gUseTouchscreenMode && !touch_is_trackpad_mode()) {
                mouseHideCursor();
                _mouse_set_position(currentCentroid.x, currentCentroid.y);
                mouseShowCursor();
            }
        }
    }
}

bool touch_get_gesture(Gesture* gesture)
{
    if (gestureEventsQueue.empty()) {
        return false;
    }

    *gesture = gestureEventsQueue.top();
    gestureEventsQueue.pop();

    return true;
}

void touch_set_touchscreen_mode(const bool value)
{
    gUseTouchscreenMode = value;
}

bool touch_get_touchscreen_mode()
{
    return gUseTouchscreenMode;
}

// Fallout Classic: [input] touch_mode=trackpad. The screens still say when
// they would rather be touched directly (touch_get_touchscreen_mode), but
// the cursor never jumps to the finger.
bool touch_is_trackpad_mode()
{
    return compat_stricmp(settings.input.touch_mode.c_str(), "trackpad") == 0;
}

// Fallout Classic: the inches of the display a game pixel covers, from the
// display's density. Asking for the density is a call into Java on Android,
// so the answer is kept until the renderer's scale changes.
static float touchInchesPerGamePixel()
{
    static float cachedScale;
    static float inchesPerGamePixel = 1.0f / TRACKPAD_UNITS_PER_INCH;

    // The renderer's scale is display pixels per game pixel.
    float scaleX = 0.0f;
    float scaleY = 0.0f;
    if (gSdlRenderer != nullptr) {
        SDL_RenderGetScale(gSdlRenderer, &scaleX, &scaleY);
    }

    if (scaleX != cachedScale) {
        cachedScale = scaleX;
        inchesPerGamePixel = 1.0f / TRACKPAD_UNITS_PER_INCH;

        float dpi;
        if (scaleX > 0.0f
            && gSdlWindow != nullptr
            && SDL_GetDisplayDPI(SDL_GetWindowDisplayIndex(gSdlWindow), &dpi, nullptr, nullptr) == 0
            && dpi > 0.0f) {
            inchesPerGamePixel = scaleX / dpi;
        }
    }

    return inchesPerGamePixel;
}

// Fallout Classic: [input] touch_hold_deadzone in game pixels. In trackpad
// mode a finger that stays this close to where it came down is held, not
// moved: it neither starts a pan nor moves the cursor during a hold.
float touch_get_hold_deadzone()
{
    return settings.input.touch_hold_deadzone / TRACKPAD_UNITS_PER_INCH / touchInchesPerGamePixel();
}

// Fallout Classic: [input] touch_snap_radius in game pixels.
float touch_get_snap_radius()
{
    return settings.input.touch_snap_radius / TRACKPAD_UNITS_PER_INCH / touchInchesPerGamePixel();
}

void touch_set_cursor_settled()
{
    gCursorSettled = true;
}

bool touch_consume_cursor_settled()
{
    bool settled = gCursorSettled;
    gCursorSettled = false;
    return settled;
}

// Fallout Classic: the cursor's movement for a finger's (both in game
// pixels, as gestures report them) in trackpad mode. The finger's travel is
// measured in inches, so the cursor covers the same part of the game for
// the same travel on any screen: 160 game pixels an inch at a
// touch_cursor_speed of 100. What a move leaves over is carried to the next
// one.
void touch_get_trackpad_delta(int dx, int dy, int* cursorDx, int* cursorDy)
{
    static float remainderX;
    static float remainderY;

    float factor = touchInchesPerGamePixel() * TRACKPAD_UNITS_PER_INCH * settings.input.touch_cursor_speed / 100.0f;

    float x = dx * factor + remainderX;
    float y = dy * factor + remainderY;
    *cursorDx = static_cast<int>(x);
    *cursorDy = static_cast<int>(y);
    remainderX = x - *cursorDx;
    remainderY = y - *cursorDy;
}

void touch_set_pan_mode(const bool value)
{
    gUsePanMode = value;
}

bool touch_get_pan_mode()
{
    return gUsePanMode;
}
} // namespace fallout
