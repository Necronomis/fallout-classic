#include "controller.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#if __ANDROID__
#include <jni.h>
#endif

#include "color.h"
#include "config.h"
#include "debug.h"
#include "draw.h"
#include "input.h"
#include "interface.h"
#include "map.h"
#include "platform_compat.h"
#include "platform/ios/quick_toolbar.h"
#include "quick_actions.h"
#include "settings.h"
#include "svga.h"
#include "text_font.h"
#include "window_manager.h"

namespace fallout {

// Fallout Classic: game controllers through SDL's GameController API, which
// takes Bluetooth and USB pads and handhelds that present as one. Nothing is
// opened until a controller is connected. The left stick moves the cursor,
// the buttons do what controller.ini in the game folder binds them to (it is
// written with the defaults the first time a controller is used), and a
// held D-pad direction opens a radial menu over the map whose slice the
// right stick picks.

#define CONTROLLER_INI "controller.ini"
#define VIRTUAL_CONTROLLER_SCRIPT "virtual_controller.txt"

// Stick travel ignored around the centre, of 32767.
#define STICK_DEADZONE 0.18f

// L2 pressed past this slows the cursor for fine aim.
#define TRIGGER_PRECISION 0.2f
#define PRECISION_FACTOR 0.35f

// The cursor's speed at controller_cursor_speed=100, in game pixels a
// second with the stick all the way over, and how long acceleration takes
// to reach its full value.
#define CURSOR_SPEED 480.0f
#define CURSOR_ACCELERATION_TIME 1000.0f

// How long a D-pad direction is held before its radial shows; a shorter
// press repeats the radial's last pick.
#define RADIAL_HOLD_TIME 200

// The right stick's pan of the map: a step at most this often, in ms.
#define PAN_INTERVAL 60

// A controller is the one in use for this long after its last input.
#define CONTROLLER_IN_USE_TIME 10000

static constexpr float kPi = 3.14159265f;

enum Radial {
    RADIAL_UP,
    RADIAL_DOWN,
    RADIAL_LEFT,
    RADIAL_RIGHT,
    RADIAL_COUNT,
};

struct RadialDescription {
    const char* section;
    const char* title;
    const char* defaults;
};

static const RadialDescription kRadials[RADIAL_COUNT] = {
    { "radial_up", "FIGHT", "end_turn,end_combat,reload,swap_hands,sneak" },
    { "radial_down", "GAME", "quicksave,quickload,highlight" },
    { "radial_left", "SKILLS", "sneak,lockpick,steal,traps,first_aid,doctor,science,repair" },
    { "radial_right", "SCREENS", "inventory,character,pipboy,map,crafting,skilldex" },
};

struct ButtonDefault {
    SDL_GameControllerButton button;
    QuickAction action;
};

static const ButtonDefault kButtonDefaults[] = {
    { SDL_CONTROLLER_BUTTON_A, QUICK_ACTION_LEFT_CLICK },
    { SDL_CONTROLLER_BUTTON_B, QUICK_ACTION_RIGHT_CLICK },
    { SDL_CONTROLLER_BUTTON_X, QUICK_ACTION_RELOAD },
    { SDL_CONTROLLER_BUTTON_Y, QUICK_ACTION_SWAP_HANDS },
    { SDL_CONTROLLER_BUTTON_BACK, QUICK_ACTION_PIPBOY },
    { SDL_CONTROLLER_BUTTON_GUIDE, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_START, QUICK_ACTION_MENU },
    { SDL_CONTROLLER_BUTTON_LEFTSTICK, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_RIGHTSTICK, QUICK_ACTION_CENTER },
    { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, QUICK_ACTION_RIGHT_CLICK },
    { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, QUICK_ACTION_LEFT_CLICK },
    { SDL_CONTROLLER_BUTTON_DPAD_UP, QUICK_ACTION_RADIAL_UP },
    { SDL_CONTROLLER_BUTTON_DPAD_DOWN, QUICK_ACTION_RADIAL_DOWN },
    { SDL_CONTROLLER_BUTTON_DPAD_LEFT, QUICK_ACTION_RADIAL_LEFT },
    { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, QUICK_ACTION_RADIAL_RIGHT },
    { SDL_CONTROLLER_BUTTON_MISC1, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_PADDLE1, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_PADDLE2, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_PADDLE3, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_PADDLE4, QUICK_ACTION_NONE },
    { SDL_CONTROLLER_BUTTON_TOUCHPAD, QUICK_ACTION_NONE },
};

struct VirtualControllerCommand {
    enum Type {
        kButton,
        kAxis,
        kWait,
    } type;
    int index;
    int value;
};

static bool gControllerInitialized = false;
static SDL_GameController* gController = nullptr;
static SDL_JoystickID gControllerInstanceId = -1;
static unsigned int gControllerLastInput = 0;

// Joysticks SDL does not know as controllers, opened only so their buttons
// can be logged.
static std::vector<SDL_Joystick*> gOtherJoysticks;

static bool gBindingsLoaded = false;
static QuickAction gButtonBindings[SDL_CONTROLLER_BUTTON_MAX];
static std::vector<QuickAction> gRadialSlices[RADIAL_COUNT];
static QuickAction gRadialLastPick[RADIAL_COUNT];

static bool gLeftButtonHeld = false;
static bool gRightButtonHeld = false;

static unsigned int gCursorLastTick = 0;
static unsigned int gCursorFullTiltSince = 0;
static float gCursorRemainderX = 0.0f;
static float gCursorRemainderY = 0.0f;
static int gCursorDx = 0;
static int gCursorDy = 0;

static unsigned int gPanLastStep = 0;

// The D-pad direction held for a radial, when it went down, whether the
// radial is drawn and the slice picked.
static int gRadial = -1;
static unsigned int gRadialDownTime = 0;
static bool gRadialOpen = false;
static int gRadialSelection = -1;
static int gRadialWindow = -1;
static int gRadialDrawnSelection = -2;

static int gVirtualJoystickIndex = -1;
static SDL_Joystick* gVirtualJoystick = nullptr;
static std::deque<VirtualControllerCommand> gVirtualCommands;
static unsigned int gVirtualNextCommandTime = 0;
static unsigned int gVirtualLastPoll = 0;
static time_t gVirtualScriptTime = 0;
static long long gVirtualScriptSize = -1;

#if __ANDROID__
// Key events Android delivered, from MainActivity, for the log; they come on
// the UI thread.
static std::mutex gAndroidKeyLogMutex;
static std::vector<std::string> gAndroidKeyLog;
#endif

static void controllerOpen(int deviceIndex);
static void controllerLoadBindings();
static void controllerWriteDefaultBindings();
static void controllerHandleButton(SDL_GameControllerButton button, bool pressed);
static void controllerUpdateCursor();
static void controllerUpdatePan();
static void radialUpdate();
static void radialClose();
static void radialDraw();
static void virtualControllerAttach();
static void virtualControllerTick();

static float controllerAxis(SDL_GameControllerAxis axis)
{
    if (gController == nullptr) {
        return 0.0f;
    }
    return SDL_GameControllerGetAxis(gController, axis) / 32767.0f;
}

// A stick's position with the dead zone taken out, its length 0 to 1.
static void controllerStick(SDL_GameControllerAxis axisX, SDL_GameControllerAxis axisY, float* xPtr, float* yPtr, float* lengthPtr)
{
    float x = controllerAxis(axisX);
    float y = controllerAxis(axisY);
    float length = sqrtf(x * x + y * y);
    if (length < STICK_DEADZONE) {
        *xPtr = 0.0f;
        *yPtr = 0.0f;
        *lengthPtr = 0.0f;
        return;
    }

    float scaled = std::min((length - STICK_DEADZONE) / (1.0f - STICK_DEADZONE), 1.0f);
    *xPtr = x / length * scaled;
    *yPtr = y / length * scaled;
    *lengthPtr = scaled;
}

static void controllerTouch()
{
    gControllerLastInput = SDL_GetTicks();
}

void controllerInit()
{
    if (gControllerInitialized) {
        return;
    }

    // Android's accelerometer would otherwise be a joystick, kept awake.
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");

    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        debugPrint("Controller: %s\n", SDL_GetError());
        return;
    }

    gControllerInitialized = true;
    gBindingsLoaded = false;
    gControllerLastInput = 0;
    gLeftButtonHeld = false;
    gRightButtonHeld = false;
    gCursorLastTick = 0;
    gCursorFullTiltSince = 0;
    gCursorRemainderX = 0.0f;
    gCursorRemainderY = 0.0f;
    gCursorDx = 0;
    gCursorDy = 0;
    gPanLastStep = 0;
    std::fill(gButtonBindings, gButtonBindings + SDL_CONTROLLER_BUTTON_MAX, QUICK_ACTION_NONE);
    std::fill(gRadialLastPick, gRadialLastPick + RADIAL_COUNT, QUICK_ACTION_NONE);

    if (settings.debug.virtual_controller) {
        gVirtualCommands.clear();
        gVirtualScriptTime = 0;
        gVirtualScriptSize = -1;
        virtualControllerAttach();
    }

    // A controller already plugged in is announced by an event in the queue,
    // which a Fallout Classic title or chapter clears before it shows; open
    // it now instead.
    for (int index = 0; index < SDL_NumJoysticks(); index++) {
        if (SDL_IsGameController(index)) {
            controllerOpen(index);
            break;
        }
    }
}

void controllerExit()
{
    if (!gControllerInitialized) {
        return;
    }

    radialClose();

    if (gController != nullptr) {
        SDL_GameControllerClose(gController);
        gController = nullptr;
    }

    for (SDL_Joystick* joystick : gOtherJoysticks) {
        SDL_JoystickClose(joystick);
    }
    gOtherJoysticks.clear();

    if (gVirtualJoystick != nullptr) {
        SDL_JoystickClose(gVirtualJoystick);
        gVirtualJoystick = nullptr;
    }
    if (gVirtualJoystickIndex != -1) {
        SDL_JoystickDetachVirtual(gVirtualJoystickIndex);
        gVirtualJoystickIndex = -1;
    }

    SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    gControllerInitialized = false;
}

static void controllerOpen(int deviceIndex)
{
    if (gController != nullptr) {
        return;
    }

    gController = SDL_GameControllerOpen(deviceIndex);
    if (gController == nullptr) {
        debugPrint("Controller: cannot open %s: %s\n", SDL_GameControllerNameForIndex(deviceIndex), SDL_GetError());
        return;
    }

    gControllerInstanceId = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(gController));
#if __ANDROID__
    quickToolbarHide();
#endif

    char* mapping = SDL_GameControllerMapping(gController);
    debugPrint("Controller: %s connected (mapping %s)\n", SDL_GameControllerName(gController), mapping != nullptr ? mapping : "none");
    SDL_free(mapping);

    if (!gBindingsLoaded) {
        controllerLoadBindings();
    }
}

static void controllerClose()
{
    radialClose();
    SDL_GameControllerClose(gController);
    gController = nullptr;
    gControllerInstanceId = -1;
    gLeftButtonHeld = false;
    gRightButtonHeld = false;

    // Another controller still connected takes over.
    for (int index = 0; index < SDL_NumJoysticks(); index++) {
        if (SDL_IsGameController(index)) {
            controllerOpen(index);
            break;
        }
    }
#if __ANDROID__
    if (gController == nullptr && !interfaceBarIsHidden()) {
        quickToolbarShow();
    }
#endif
}

void controllerHandleEvent(const SDL_Event* event)
{
    if (!gControllerInitialized) {
        return;
    }

    switch (event->type) {
    case SDL_CONTROLLERDEVICEADDED:
        controllerOpen(event->cdevice.which);
        break;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (gController != nullptr && event->cdevice.which == gControllerInstanceId) {
            debugPrint("Controller: %s disconnected\n", SDL_GameControllerName(gController));
            controllerClose();
        }
        break;
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
        if (event->cbutton.which == gControllerInstanceId) {
            controllerTouch();
            controllerHandleButton(static_cast<SDL_GameControllerButton>(event->cbutton.button), event->type == SDL_CONTROLLERBUTTONDOWN);
        }
        break;
    case SDL_CONTROLLERAXISMOTION:
        if (event->caxis.which == gControllerInstanceId && abs(event->caxis.value) > 32767 * STICK_DEADZONE) {
            controllerTouch();
        }
        break;
    case SDL_JOYDEVICEADDED:
        if (!SDL_IsGameController(event->jdevice.which)) {
            SDL_Joystick* joystick = SDL_JoystickOpen(event->jdevice.which);
            if (joystick != nullptr) {
                debugPrint("Controller: %s is a joystick SDL does not know as a controller (%d buttons, %d axes)\n",
                    SDL_JoystickName(joystick), SDL_JoystickNumButtons(joystick), SDL_JoystickNumAxes(joystick));
                gOtherJoysticks.push_back(joystick);
            }
        }
        break;
    case SDL_JOYDEVICEREMOVED:
        for (auto it = gOtherJoysticks.begin(); it != gOtherJoysticks.end(); it++) {
            if (SDL_JoystickInstanceID(*it) == event->jdevice.which) {
                SDL_JoystickClose(*it);
                gOtherJoysticks.erase(it);
                break;
            }
        }
        break;
    case SDL_JOYBUTTONDOWN:
        for (SDL_Joystick* joystick : gOtherJoysticks) {
            if (SDL_JoystickInstanceID(joystick) == event->jbutton.which) {
                debugPrint("Controller: %s button %d is not a controller button\n", SDL_JoystickName(joystick), event->jbutton.button);
                break;
            }
        }
        break;
    }
}

static void controllerHandleButton(SDL_GameControllerButton button, bool pressed)
{
    if (button < 0 || button >= SDL_CONTROLLER_BUTTON_MAX) {
        return;
    }

    QuickAction action = gButtonBindings[button];
    if (action == QUICK_ACTION_NONE) {
        if (pressed) {
            debugPrint("Controller: button %s (%d) is not bound\n", SDL_GameControllerGetStringForButton(button), button);
        }
        return;
    }

    switch (action) {
    case QUICK_ACTION_LEFT_CLICK:
        gLeftButtonHeld = pressed;
        break;
    case QUICK_ACTION_RIGHT_CLICK:
        gRightButtonHeld = pressed;
        break;
    case QUICK_ACTION_RADIAL_UP:
    case QUICK_ACTION_RADIAL_DOWN:
    case QUICK_ACTION_RADIAL_LEFT:
    case QUICK_ACTION_RADIAL_RIGHT: {
        int radial = RADIAL_UP + (action - QUICK_ACTION_RADIAL_UP);
        if (pressed) {
            if (gRadial == -1 && !inputIsCombatAnimation() && quickActionsMapIsShown()) {
                gRadial = radial;
                gRadialDownTime = SDL_GetTicks();
                gRadialOpen = false;
                gRadialSelection = -1;
            }
        } else if (gRadial == radial) {
            QuickAction pick = QUICK_ACTION_NONE;
            if (gRadialOpen) {
                if (gRadialSelection != -1) {
                    pick = gRadialSlices[radial][gRadialSelection];
                    gRadialLastPick[radial] = pick;
                }
            } else {
                pick = gRadialLastPick[radial];
            }
            radialClose();
            if (pick != QUICK_ACTION_NONE) {
                quickActionRun(pick);
            }
        }
        break;
    }
    default:
        if (pressed) {
            quickActionRun(action);
        }
        break;
    }
}

void controllerTick()
{
    if (!gControllerInitialized) {
        return;
    }

    if (gVirtualJoystickIndex != -1) {
        virtualControllerTick();
    }

#if __ANDROID__
    {
        std::lock_guard<std::mutex> lock(gAndroidKeyLogMutex);
        for (const std::string& line : gAndroidKeyLog) {
            debugPrint("%s", line.c_str());
        }
        gAndroidKeyLog.clear();
    }
#endif

    if (gController == nullptr) {
        return;
    }

    controllerUpdateCursor();
    radialUpdate();
    if (gRadial == -1) {
        controllerUpdatePan();
    }
}

static void controllerUpdateCursor()
{
    unsigned int now = SDL_GetTicks();
    unsigned int elapsed = gCursorLastTick != 0 ? now - gCursorLastTick : 0;
    gCursorLastTick = now;
    elapsed = std::min(elapsed, 100u);

    float x;
    float y;
    float length;
    controllerStick(SDL_CONTROLLER_AXIS_LEFTX, SDL_CONTROLLER_AXIS_LEFTY, &x, &y, &length);
    if (length == 0.0f) {
        gCursorFullTiltSince = 0;
        return;
    }

    // The speed goes with the square of the stick's travel: slow near the
    // centre, for aim.
    float speed = CURSOR_SPEED * settings.input.controller_cursor_speed / 100.0f * length;

    // Held all the way over, the cursor speeds up.
    if (length > 0.9f) {
        if (gCursorFullTiltSince == 0) {
            gCursorFullTiltSince = now;
        }
        float held = std::min((now - gCursorFullTiltSince) / CURSOR_ACCELERATION_TIME, 1.0f);
        speed *= 1.0f + held * settings.input.controller_cursor_acceleration / 100.0f;
    } else {
        gCursorFullTiltSince = 0;
    }

    float trigger = controllerAxis(SDL_CONTROLLER_AXIS_TRIGGERLEFT);
    if (trigger > TRIGGER_PRECISION) {
        speed *= PRECISION_FACTOR;
    }

    float distance = speed * elapsed / 1000.0f;
    float dx = x * distance + gCursorRemainderX;
    float dy = y * distance + gCursorRemainderY;
    int stepX = static_cast<int>(dx);
    int stepY = static_cast<int>(dy);
    gCursorRemainderX = dx - stepX;
    gCursorRemainderY = dy - stepY;
    gCursorDx += stepX;
    gCursorDy += stepY;
}

static void controllerUpdatePan()
{
    if (!quickActionsMapIsShown()) {
        return;
    }

    float x;
    float y;
    float length;
    controllerStick(SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY, &x, &y, &length);
    if (length < 0.3f) {
        return;
    }

    unsigned int now = SDL_GetTicks();
    if (now - gPanLastStep < static_cast<unsigned int>(PAN_INTERVAL / length)) {
        return;
    }
    gPanLastStep = now;

    int dx = x > 0.38f ? 1 : (x < -0.38f ? -1 : 0);
    int dy = y > 0.38f ? 1 : (y < -0.38f ? -1 : 0);
    if (dx != 0 || dy != 0) {
        mapScroll(dx, dy);
    }
}

bool controllerIsConnected()
{
    return gController != nullptr;
}

bool controllerHighlightHeld()
{
    return controllerAxis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 0.5f;
}

bool controllerGetMouse(int* dx, int* dy, MouseButtonEvent* buttons)
{
    if (gController == nullptr) {
        return false;
    }

    *dx = gCursorDx;
    *dy = gCursorDy;
    gCursorDx = 0;
    gCursorDy = 0;

    *buttons = MouseButtonEvent::None;
    if (gLeftButtonHeld) {
        *buttons |= MouseButtonEvent::LeftButtonDown;
    }
    if (gRightButtonHeld) {
        *buttons |= MouseButtonEvent::RightButtonDown;
    }

    return true;
}

bool controllerRumble(float strength, unsigned int length)
{
    if (gController == nullptr || SDL_GetTicks() - gControllerLastInput > CONTROLLER_IN_USE_TIME) {
        return false;
    }

    Uint16 value = static_cast<Uint16>(std::clamp(strength, 0.0f, 1.0f) * 0xFFFF);
    return SDL_GameControllerRumble(gController, value, value, length) == 0;
}

// The bindings: [buttons] name=action, and each radial's slices as a list.
static void controllerLoadBindings()
{
    gBindingsLoaded = true;

    if (compat_access(CONTROLLER_INI, 0) != 0) {
        controllerWriteDefaultBindings();
    }

    for (const ButtonDefault& entry : kButtonDefaults) {
        gButtonBindings[entry.button] = entry.action;
    }
    for (int radial = 0; radial < RADIAL_COUNT; radial++) {
        gRadialSlices[radial].clear();
    }

    Config config;
    if (!configInit(&config)) {
        return;
    }

    bool read = configRead(&config, CONTROLLER_INI, false);

    for (int button = 0; button < SDL_CONTROLLER_BUTTON_MAX; button++) {
        const char* name = SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(button));
        char* value;
        if (read && name != nullptr && configGetString(&config, "buttons", name, &value)) {
            QuickAction action = quickActionFromName(value);
            if (action == QUICK_ACTION_NONE && compat_stricmp(value, "none") != 0) {
                debugPrint("Controller: %s: unknown action \"%s\" for %s\n", CONTROLLER_INI, value, name);
            }
            gButtonBindings[button] = action;
        }
    }

    for (int radial = 0; radial < RADIAL_COUNT; radial++) {
        char* value;
        std::string slices = read && configGetString(&config, kRadials[radial].section, "slices", &value)
            ? value
            : kRadials[radial].defaults;

        size_t start = 0;
        while (start <= slices.size()) {
            size_t end = slices.find(',', start);
            if (end == std::string::npos) {
                end = slices.size();
            }

            std::string name = slices.substr(start, end - start);
            name.erase(0, name.find_first_not_of(" \t"));
            name.erase(name.find_last_not_of(" \t") + 1);
            if (!name.empty()) {
                QuickAction action = quickActionFromName(name.c_str());
                if (action != QUICK_ACTION_NONE && action < QUICK_ACTION_RADIAL_UP && gRadialSlices[radial].size() < 12) {
                    gRadialSlices[radial].push_back(action);
                } else {
                    debugPrint("Controller: %s: \"%s\" cannot be a slice of %s\n", CONTROLLER_INI, name.c_str(), kRadials[radial].section);
                }
            }
            start = end + 1;
        }
    }

    configFree(&config);
    debugPrint("Controller: bindings read from %s\n", read ? CONTROLLER_INI : "the defaults");
}

static void controllerWriteDefaultBindings()
{
    FILE* stream = compat_fopen(CONTROLLER_INI, "wt");
    if (stream == nullptr) {
        debugPrint("Controller: cannot write %s\n", CONTROLLER_INI);
        return;
    }

    fprintf(stream, "; Fallout Classic controller bindings, written with the defaults the first time a controller was used.\n");
    fprintf(stream, "; Delete this file to get the defaults back.\n");
    fprintf(stream, ";\n");
    fprintf(stream, "; Each button takes one action: left_click and right_click (held, a left click drags), radial_up,\n");
    fprintf(stream, "; radial_down, radial_left and radial_right (held, a radial menu whose slice the right stick picks; a\n");
    fprintf(stream, "; short press repeats its last pick), or one of:\n");
    fprintf(stream, ";");
    for (int action = QUICK_ACTION_MENU; action < QUICK_ACTION_RADIAL_UP; action++) {
        fprintf(stream, " %s", quickActionGetName(static_cast<QuickAction>(action)));
    }
    fprintf(stream, "\n; or none. Hold R2 to highlight. The left stick moves the cursor (slower while L2 is held), the right stick\n");
    fprintf(stream, "; scrolls the map.\n");
    fprintf(stream, "\n[buttons]\n");
    for (const ButtonDefault& entry : kButtonDefaults) {
        fprintf(stream, "%s=%s\n", SDL_GameControllerGetStringForButton(entry.button), quickActionGetName(entry.action));
    }

    fprintf(stream, "\n; A radial's slices, clockwise from the top, up to 12.\n");
    for (int radial = 0; radial < RADIAL_COUNT; radial++) {
        fprintf(stream, "\n[%s]\nslices=%s\n", kRadials[radial].section, kRadials[radial].defaults);
    }

    fclose(stream);
    debugPrint("Controller: wrote %s with the default bindings\n", CONTROLLER_INI);
}

// The radial menu: the slices' names on a circle over the centre of the map,
// the picked one lit. The right stick's direction picks the nearest slice;
// letting the stick go keeps the pick.
#define RADIAL_SIZE 300
#define RADIAL_LABEL_RADIUS 100

static void radialUpdate()
{
    if (gRadial == -1) {
        return;
    }

    if (!quickActionsMapIsShown()) {
        radialClose();
        return;
    }

    if (!gRadialOpen && SDL_GetTicks() - gRadialDownTime >= RADIAL_HOLD_TIME) {
        gRadialOpen = true;
    }

    if (!gRadialOpen) {
        return;
    }

    const std::vector<QuickAction>& slices = gRadialSlices[gRadial];
    float x;
    float y;
    float length;
    controllerStick(SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY, &x, &y, &length);
    if (length > 0.5f && !slices.empty()) {
        // Clockwise from the top.
        float angle = atan2f(x, -y);
        if (angle < 0.0f) {
            angle += 2.0f * kPi;
        }
        float sliceAngle = 2.0f * kPi / slices.size();
        gRadialSelection = static_cast<int>((angle + sliceAngle / 2.0f) / sliceAngle) % static_cast<int>(slices.size());
    }

    radialDraw();
}

static void radialDraw()
{
    if (gRadialWindow == -1) {
        int width = std::min(RADIAL_SIZE, screenGetWidth());
        int height = std::min(RADIAL_SIZE, screenGetHeight() - INTERFACE_BAR_HEIGHT);
        int x = (screenGetWidth() - width) / 2;
        int y = (screenGetHeight() - INTERFACE_BAR_HEIGHT - height) / 2;
        gRadialWindow = windowCreate(x, y, width, height, COLOR_FIRST, WINDOW_MOVE_ON_TOP | WINDOW_TRANSPARENT);
        if (gRadialWindow == -1) {
            return;
        }
        gRadialDrawnSelection = -2;
    }

    if (gRadialDrawnSelection == gRadialSelection) {
        return;
    }
    gRadialDrawnSelection = gRadialSelection;

    unsigned char* buffer = windowGetBuffer(gRadialWindow);
    int width = windowGetWidth(gRadialWindow);
    int height = windowGetHeight(gRadialWindow);
    bufferFill(buffer, width, height, width, COLOR_FIRST);

    ScopedFont font(101);
    int lineHeight = fontGetLineHeight();

    Color face = _colorTable[rgb555(0x282820)];
    Color litFace = _colorTable[rgb555(0x5A5A48)];
    Color border = _colorTable[rgb555(0x707060)];
    Color ink = _colorTable[rgb555(0xE8D898)];
    Color litInk = _colorTable[rgb555(0xFFFF80)];

    int centerX = width / 2;
    int centerY = height / 2;
    int radius = std::min(RADIAL_LABEL_RADIUS, std::min(width, height) / 2 - 20);

    // A ring of dots, and the radial's name in the middle.
    for (int step = 0; step < 72; step++) {
        float angle = step * 2.0f * kPi / 72;
        int px = centerX + static_cast<int>(sinf(angle) * radius);
        int py = centerY - static_cast<int>(cosf(angle) * radius);
        bufferFill(buffer + py * width + px, 2, 2, width, border);
    }

    auto drawBox = [&](int boxX, int boxY, const char* text, bool lit) {
        int textWidth = fontGetStringWidth(text);
        int boxWidth = textWidth + 10;
        int boxHeight = lineHeight + 8;
        boxX = std::clamp(boxX - boxWidth / 2, 0, width - boxWidth);
        boxY = std::clamp(boxY - boxHeight / 2, 0, height - boxHeight);
        bufferFill(buffer + boxY * width + boxX, boxWidth, boxHeight, width, lit ? litFace : face);
        bufferDrawRect(buffer, width, boxX, boxY, boxX + boxWidth - 1, boxY + boxHeight - 1, lit ? litInk : border);
        fontDrawText(buffer + (boxY + 4) * width + boxX + 5, text, textWidth, width, lit ? litInk : ink);
    };

    drawBox(centerX, centerY, kRadials[gRadial].title, false);

    const std::vector<QuickAction>& slices = gRadialSlices[gRadial];
    for (size_t index = 0; index < slices.size(); index++) {
        float angle = index * 2.0f * kPi / slices.size();
        int px = centerX + static_cast<int>(sinf(angle) * radius);
        int py = centerY - static_cast<int>(cosf(angle) * radius);
        drawBox(px, py, quickActionGetLabel(slices[index]), static_cast<int>(index) == gRadialSelection);
    }

    windowRefresh(gRadialWindow);
}

static void radialClose()
{
    if (gRadialWindow != -1) {
        windowDestroy(gRadialWindow);
        gRadialWindow = -1;
    }
    gRadial = -1;
    gRadialOpen = false;
    gRadialSelection = -1;
}

// [debug] virtual_controller: SDL's virtual joystick as a controller, its
// buttons and axes set from virtual_controller.txt in the game folder. The
// file is read again each time it changes; its lines are "button NAME 1|0",
// "axis NAME -32768..32767" and "wait MS", with SDL's names for buttons and
// axes (a, b, dpup, leftx, righttrigger...).
static void virtualControllerAttach()
{
    SDL_VirtualJoystickDesc desc;
    SDL_zero(desc);
    desc.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    desc.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    desc.naxes = SDL_CONTROLLER_AXIS_MAX;
    desc.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
    desc.vendor_id = 0x0FC0;
    desc.product_id = 0x0001;
    desc.name = "Fallout Classic virtual controller";

    gVirtualJoystickIndex = SDL_JoystickAttachVirtualEx(&desc);
    if (gVirtualJoystickIndex < 0) {
        debugPrint("Controller: no virtual controller: %s\n", SDL_GetError());
        gVirtualJoystickIndex = -1;
        return;
    }

    gVirtualJoystick = SDL_JoystickOpen(gVirtualJoystickIndex);

    // A script left from an earlier run is not run again.
    struct stat info;
    if (stat(VIRTUAL_CONTROLLER_SCRIPT, &info) == 0) {
        gVirtualScriptTime = info.st_mtime;
        gVirtualScriptSize = info.st_size;
    }
    debugPrint("Controller: virtual controller attached, driven from %s\n", VIRTUAL_CONTROLLER_SCRIPT);
}

static void virtualControllerTick()
{
    unsigned int now = SDL_GetTicks();

    if (now - gVirtualLastPoll >= 100) {
        gVirtualLastPoll = now;

        struct stat info;
        if (stat(VIRTUAL_CONTROLLER_SCRIPT, &info) == 0
            && (info.st_mtime != gVirtualScriptTime || info.st_size != gVirtualScriptSize)) {
            gVirtualScriptTime = info.st_mtime;
            gVirtualScriptSize = info.st_size;

            FILE* stream = compat_fopen(VIRTUAL_CONTROLLER_SCRIPT, "rt");
            if (stream != nullptr) {
                gVirtualCommands.clear();
                gVirtualNextCommandTime = now;

                char line[128];
                while (fgets(line, sizeof(line), stream) != nullptr) {
                    char kind[16];
                    char name[32];
                    int value;
                    VirtualControllerCommand command;
                    if (sscanf(line, "%15s %31s %d", kind, name, &value) == 3) {
                        if (strcmp(kind, "button") == 0) {
                            command.type = VirtualControllerCommand::kButton;
                            command.index = SDL_GameControllerGetButtonFromString(name);
                        } else if (strcmp(kind, "axis") == 0) {
                            command.type = VirtualControllerCommand::kAxis;
                            command.index = SDL_GameControllerGetAxisFromString(name);
                        } else {
                            continue;
                        }
                        if (command.index < 0) {
                            continue;
                        }
                        command.value = value;
                    } else if (sscanf(line, "wait %d", &value) == 1) {
                        command.type = VirtualControllerCommand::kWait;
                        command.index = 0;
                        command.value = value;
                    } else {
                        continue;
                    }
                    gVirtualCommands.push_back(command);
                }
                fclose(stream);
                debugPrint("Controller: %d virtual controller commands read\n", static_cast<int>(gVirtualCommands.size()));
            }
        }
    }

    while (!gVirtualCommands.empty() && static_cast<int>(now - gVirtualNextCommandTime) >= 0) {
        VirtualControllerCommand command = gVirtualCommands.front();
        gVirtualCommands.pop_front();

        switch (command.type) {
        case VirtualControllerCommand::kButton:
            SDL_JoystickSetVirtualButton(gVirtualJoystick, command.index, command.value != 0 ? SDL_PRESSED : SDL_RELEASED);
            break;
        case VirtualControllerCommand::kAxis:
            SDL_JoystickSetVirtualAxis(gVirtualJoystick, command.index, static_cast<Sint16>(std::clamp(command.value, -32768, 32767)));
            break;
        case VirtualControllerCommand::kWait:
            gVirtualNextCommandTime = now + command.value;
            break;
        }
    }
}

} // namespace fallout

#if __ANDROID__
// Fallout Classic: MainActivity hands every key Android delivers here, for
// the log, so a phone's own buttons (a Red Magic's shoulder triggers) can be
// told apart even when SDL has no key for them.
extern "C" JNIEXPORT void JNICALL Java_com_alexbatalov_fallout2ce_MainActivity_nativeLogKey(JNIEnv* env, jclass, jint keyCode, jstring keyName, jint scanCode, jint source, jstring deviceName)
{
    const char* key = keyName != nullptr ? env->GetStringUTFChars(keyName, nullptr) : nullptr;
    const char* device = deviceName != nullptr ? env->GetStringUTFChars(deviceName, nullptr) : nullptr;

    char line[256];
    snprintf(line, sizeof(line), "Key: Android key %d (%s), scan code %d, source 0x%x, from %s\n",
        keyCode, key != nullptr ? key : "?", scanCode, source, device != nullptr ? device : "?");

    if (key != nullptr) {
        env->ReleaseStringUTFChars(keyName, key);
    }
    if (device != nullptr) {
        env->ReleaseStringUTFChars(deviceName, device);
    }

    std::lock_guard<std::mutex> lock(fallout::gAndroidKeyLogMutex);
    if (fallout::gAndroidKeyLog.size() < 64) {
        fallout::gAndroidKeyLog.emplace_back(line);
    }
}
#endif
