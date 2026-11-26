#include "screen_effects.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "color.h"
#include "game.h"
#include "input.h"
#include "map.h"
#include "memory.h"
#include "settings.h"
#include "svga.h"
#include "window_manager.h"

namespace fallout {

// MapBlurFX (mods\MapBlurFX.dat): over these screens the map is blurred
// (a 7x7 Gaussian, sigma 2), its colours 80% saturated and 80% bright, as
// mapblur.fx does with MapBlurFX.ini's defaults: Esc menu, character screen,
// Pip-Boy, automap; Inventory=1 adds inventory, use and loot; Dialog=1 adds
// dialogue unless the map is hidden behind it (the HRP's
// DIALOG_SCRN_BACKGROUND). The shader fades in over 150 ms; here the map is
// blurred at once, and it stays still while blurred.
static constexpr unsigned int kMapBlurModes = GameMode::kOptions | GameMode::kEditor | GameMode::kPipboy
    | GameMode::kAutomap | GameMode::kInventory | GameMode::kUseOn | GameMode::kLoot;

static constexpr float kMapBlurWeights[7] = { 0.006f, 0.061f, 0.242f, 0.382f, 0.242f, 0.061f, 0.006f };
static constexpr float kMapBlurSaturation = 0.8f;
static constexpr float kMapBlurBrightness = 0.8f;

static bool gMapBlurActive = false;
static unsigned char* gMapBlurOriginalBuffer = nullptr;

// From internal_malloc, as every window buffer is: the window manager frees
// whatever buffer the map window holds when the game is closed.
static unsigned char* gMapBlurBuffer = nullptr;

// RadsWarn.fx with sfall-mods.ini's [GameFX] (IconDelay=1500,
// IconBlinkCount=2): a radiation sign fades in and out twice in 3 seconds,
// in the top right corner of the map, at 1.2 times its 70 pixels on a
// 720-line screen. The sign is drawn here, not taken from Olympus's art.
static constexpr unsigned int kRadiationIconDelay = 1500;
static constexpr unsigned int kRadiationIconDuration = kRadiationIconDelay * 2;

static int gRadiationIconWindow = -1;
static int gRadiationIconUnderWindow = -1;
static unsigned int gRadiationIconStart = 0;
static int gRadiationIconSize = 0;
static std::vector<float> gRadiationIconShape;

static void mapBlurOn();
static void mapBlurOff();
static void radiationIconTicker();
static void radiationIconStop();

static void colorToRgb(unsigned char color, float* rgb)
{
    int value = Color2RGB(static_cast<Color>(color));
    rgb[0] = static_cast<float>((value >> 10) & 0x1F);
    rgb[1] = static_cast<float>((value >> 5) & 0x1F);
    rgb[2] = static_cast<float>(value & 0x1F);
}

static unsigned char rgbToColor(float r, float g, float b)
{
    int ri = std::clamp(static_cast<int>(r + 0.5f), 0, 31);
    int gi = std::clamp(static_cast<int>(g + 0.5f), 0, 31);
    int bi = std::clamp(static_cast<int>(b + 0.5f), 0, 31);
    return _colorTable[(ri << 10) | (gi << 5) | bi];
}

void screenEffectsGameModeChanged(unsigned int previousGameMode, unsigned int gameMode)
{
    unsigned int modes = kMapBlurModes;
    if (!settings.ui.dialog_hide_map) {
        modes |= GameMode::kDialog;
    }

    bool wanted = settings.ui.map_blur
        && (gameMode & modes) != 0
        && (gameMode & GameMode::kWorldmap) == 0;
    if (wanted && !gMapBlurActive) {
        mapBlurOn();
    } else if (!wanted && gMapBlurActive) {
        mapBlurOff();
    }

    // gl_warning_fx puts the sign away when the world map opens or closes.
    if (((previousGameMode ^ gameMode) & GameMode::kWorldmap) != 0) {
        radiationIconStop();
    }
}

void screenEffectsReset()
{
    if (gMapBlurActive) {
        mapBlurOff();
    }
    radiationIconStop();
}

static void mapBlurOn()
{
    Window* window = windowGetWindow(gIsoWindow);
    if (window == nullptr || window->buffer == nullptr) {
        return;
    }

    int width = window->width;
    int height = window->height;
    size_t size = static_cast<size_t>(width) * height;

    // Four floats a colour, the last unused: the compiler turns each tap
    // into one multiply and one add of a whole vector.
    float palette[256][4] = {};
    for (int color = 0; color < 256; color++) {
        colorToRgb(static_cast<unsigned char>(color), palette[color]);
    }

    // The horizontal pass of a row, kept for the seven rows the vertical
    // pass reads at a time.
    const size_t rowSize = static_cast<size_t>(width) * 4;
    std::vector<float> rows(rowSize * 7);
    int rowsBlurred = 0;

    gMapBlurBuffer = static_cast<unsigned char*>(internal_malloc(size));
    if (gMapBlurBuffer == nullptr) {
        return;
    }

    for (int y = 0; y < height; y++) {
        for (int last = std::min(y + 3, height - 1); rowsBlurred <= last; rowsBlurred++) {
            const unsigned char* src = window->buffer + static_cast<size_t>(rowsBlurred) * width;
            float* dest = &(rows[rowSize * (rowsBlurred % 7)]);
            for (int x = 0; x < width; x++) {
                bool inside = x >= 3 && x < width - 3;
                float sum[4] = { 0, 0, 0, 0 };
                for (int k = -3; k <= 3; k++) {
                    const float* rgb = palette[src[inside ? x + k : std::clamp(x + k, 0, width - 1)]];
                    for (int c = 0; c < 4; c++) {
                        sum[c] += rgb[c] * kMapBlurWeights[k + 3];
                    }
                }
                memcpy(dest + x * 4, sum, sizeof(sum));
            }
        }

        const float* taps[7];
        for (int k = -3; k <= 3; k++) {
            taps[k + 3] = &(rows[rowSize * (std::clamp(y + k, 0, height - 1) % 7)]);
        }

        for (int x = 0; x < width; x++) {
            float sum[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < 7; k++) {
                const float* src = taps[k] + x * 4;
                for (int c = 0; c < 4; c++) {
                    sum[c] += src[c] * kMapBlurWeights[k];
                }
            }

            float grey = sum[0] * 0.3f + sum[1] * 0.59f + sum[2] * 0.11f;
            for (int c = 0; c < 3; c++) {
                sum[c] = (grey + (sum[c] - grey) * kMapBlurSaturation) * kMapBlurBrightness;
            }

            gMapBlurBuffer[static_cast<size_t>(y) * width + x] = rgbToColor(sum[0], sum[1], sum[2]);
        }
    }

    // The tile engine keeps drawing into the window's own buffer; the screen
    // shows the blurred copy until the screens close.
    gMapBlurOriginalBuffer = window->buffer;
    window->buffer = gMapBlurBuffer;
    gMapBlurActive = true;
    windowRefresh(gIsoWindow);
}

static void mapBlurOff()
{
    // A map window that is gone took the blurred buffer with it.
    Window* window = windowGetWindow(gIsoWindow);
    if (window != nullptr) {
        if (window->buffer == gMapBlurBuffer) {
            window->buffer = gMapBlurOriginalBuffer;
        }
        internal_free(gMapBlurBuffer);
    }

    gMapBlurActive = false;
    gMapBlurOriginalBuffer = nullptr;
    gMapBlurBuffer = nullptr;

    if (window != nullptr) {
        windowRefresh(gIsoWindow);
    }
}

// The trefoil in a ring: how much of each pixel the sign covers, 0 to 1,
// four samples a pixel.
static void radiationIconBuildShape(int size)
{
    gRadiationIconShape.assign(static_cast<size_t>(size) * size, 0.0f);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float covered = 0.0f;
            for (int sy = 0; sy < 2; sy++) {
                for (int sx = 0; sx < 2; sx++) {
                    float u = ((x + 0.25f + 0.5f * sx) / size) * 2.0f - 1.0f;
                    float v = 1.0f - ((y + 0.25f + 0.5f * sy) / size) * 2.0f;
                    float r = sqrtf(u * u + v * v);
                    float angle = atan2f(v, u) * 180.0f / 3.14159265f;
                    if (angle < 0) {
                        angle += 360.0f;
                    }

                    bool inside = r < 0.17f || (r > 0.84f && r < 0.95f);
                    if (!inside && r > 0.25f && r < 0.74f) {
                        // Blades centred on 30, 150 and 270 degrees, 60 wide.
                        float sector = fmodf(angle + 30.0f, 120.0f);
                        inside = sector < 60.0f;
                    }

                    if (inside) {
                        covered += 0.25f;
                    }
                }
            }
            gRadiationIconShape[static_cast<size_t>(y) * size + x] = covered;
        }
    }
}

void screenEffectsRadiationGained()
{
    if (!settings.ui.radiation_warning_icon) {
        return;
    }

    gRadiationIconStart = getTicks();
    if (gRadiationIconWindow != -1) {
        return;
    }

    int size = std::max(24, screenGetHeight() * 84 / 720);
    int x;
    int y;
    if (GameMode::isInGameMode(GameMode::kWorldmap)) {
        // gl_warning_fx: 250 left of the world map window's right edge, 15 down.
        int worldmapWindow = windowGetAtPoint(screenGetWidth() / 2, screenGetHeight() / 2);
        Window* window = windowGetWindow(worldmapWindow);
        if (window == nullptr) {
            return;
        }
        x = window->rect.right + 1 - 250;
        y = window->rect.top + 15;
    } else {
        x = screenGetWidth() - size - 16;
        y = 5;
    }

    gRadiationIconUnderWindow = windowGetAtPoint(x + size / 2, y + size / 2);
    if (windowGetWindow(gRadiationIconUnderWindow) == nullptr) {
        return;
    }

    gRadiationIconWindow = windowCreate(x, y, size, size, COLOR_BLACK, WINDOW_MOVE_ON_TOP);
    if (gRadiationIconWindow == -1) {
        return;
    }

    if (gRadiationIconSize != size) {
        radiationIconBuildShape(size);
        gRadiationIconSize = size;
    }

    tickersAdd(radiationIconTicker);
    radiationIconTicker();
}

static void radiationIconStop()
{
    if (gRadiationIconWindow != -1) {
        tickersRemove(radiationIconTicker);
        windowDestroy(gRadiationIconWindow);
        gRadiationIconWindow = -1;
    }
}

// Each blink fades in over half of IconDelay and out over the other half;
// the sign is added to what lies under it, its green taking that much light
// away first (RadsWarn.fx).
static void radiationIconTicker()
{
    unsigned int elapsed = getTicksSince(gRadiationIconStart);
    Window* window = windowGetWindow(gRadiationIconWindow);
    Window* under = windowGetWindow(gRadiationIconUnderWindow);
    if (elapsed >= kRadiationIconDuration || window == nullptr || under == nullptr) {
        radiationIconStop();
        return;
    }

    float phase = static_cast<float>(elapsed % kRadiationIconDelay) / kRadiationIconDelay;
    float alpha = (phase < 0.5f ? phase : 1.0f - phase) * 2.0f;

    int size = gRadiationIconSize;
    for (int y = 0; y < size; y++) {
        int underY = window->rect.top + y - under->rect.top;
        for (int x = 0; x < size; x++) {
            int underX = window->rect.left + x - under->rect.left;
            unsigned char base = COLOR_BLACK;
            if (underX >= 0 && underX < under->width && underY >= 0 && underY < under->height) {
                base = under->buffer[underY * under->width + underX];
            }

            float rgb[3];
            colorToRgb(base, rgb);

            float green = gRadiationIconShape[static_cast<size_t>(y) * size + x] * alpha;
            float icon[3] = { 0.25f * green * 31.0f, green * 31.0f, 0.25f * green * 31.0f };
            for (int c = 0; c < 3; c++) {
                rgb[c] = rgb[c] * (1.0f - green) + icon[c] * 0.9f;
            }

            window->buffer[y * size + x] = rgbToColor(rgb[0], rgb[1], rgb[2]);
        }
    }

    windowRefresh(gRadiationIconWindow);
}

} // namespace fallout
