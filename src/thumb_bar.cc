#include "thumb_bar.h"

#include <limits.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "color.h"
#include "controller.h"
#include "debug.h"
#include "game.h"
#include "haptics.h"
#include "input.h"
#include "interface.h"
#include "platform_compat.h"
#include "quick_actions.h"
#include "settings.h"
#include "svga.h"
#include "text_font.h"
#include "touch.h"

namespace fallout {

// Fallout Classic: [ui] thumb_bar. Translucent touch buttons at one side of
// the game picture, touched where they are (never trackpad), for what a
// keyboard would do on the map. They sit in the black margin beside the
// picture when there is one wide enough, otherwise over the edge of the map
// above the interface bar. They are drawn as game pixels (the game's palette,
// its font, glyphs of 16x16 pixels) and shown over the presented picture in
// screen pixels, so they can use the margins the game picture leaves.
//
// The bar shows on the map; in the inventory only its Inventory button
// (which closes it); in every other screen none. A button that would do
// nothing now (End Turn outside combat) is drawn dim and does nothing.

#define THUMB_BAR_GLYPH_SIZE 16

// The size of a button aimed for, in inches, and its bounds in game pixels.
#define THUMB_BAR_BUTTON_INCHES 0.30f
#define THUMB_BAR_BUTTON_MIN 32
#define THUMB_BAR_BUTTON_MAX 72

// How long the trackpad hint shows when the map first appears, and how long
// it takes to fade, in ms.
#define TRACKPAD_HINT_DURATION 6000
#define TRACKPAD_HINT_FADE 1000

// The alpha of a button's face, its border and its glyph and label.
#define THUMB_BAR_ALPHA_FACE 150
#define THUMB_BAR_ALPHA_BORDER 200
#define THUMB_BAR_ALPHA_INK 255

struct ThumbBarButton {
    QuickAction action;
    // 16 rows of 16: '#' ink, '+' the ink's shade, anything else clear.
    const char* glyph[THUMB_BAR_GLYPH_SIZE];
};

static const ThumbBarButton kThumbBarButtons[] = {
    { QUICK_ACTION_END_TURN, {
                                 "################",
                                 ".#............#.",
                                 ".#............#.",
                                 "..#..........#..",
                                 "..##........##..",
                                 "...##......##...",
                                 "....##....##....",
                                 ".....##..##.....",
                                 ".....##..##.....",
                                 "....##....##....",
                                 "...##..++..##...",
                                 "..##..++++..##..",
                                 "..#..++++++..#..",
                                 ".#.++++++++++.#.",
                                 ".#............#.",
                                 "################",
                             } },
    { QUICK_ACTION_END_COMBAT, {
                                   "#..............#",
                                   "##............##",
                                   ".##..........##.",
                                   "..##........##..",
                                   "...##......##...",
                                   "....##....##....",
                                   ".....##..##.....",
                                   "......####......",
                                   "......####......",
                                   ".....##..##.....",
                                   "....##....##....",
                                   ".+.##......##.+.",
                                   "..++........++..",
                                   "..++........++..",
                                   ".+..+......+..+.",
                                   "+..............+",
                               } },
    { QUICK_ACTION_INVENTORY, {
                                  ".....######.....",
                                  "....#......#....",
                                  "....#......#....",
                                  "..############..",
                                  ".#............#.",
                                  ".#..########..#.",
                                  ".#..#......#..#.",
                                  ".#..########..#.",
                                  ".#............#.",
                                  ".#............#.",
                                  ".#..++++++++..#.",
                                  ".#..+......+..#.",
                                  ".#..++++++++..#.",
                                  ".#............#.",
                                  ".##############.",
                                  "................",
                              } },
    { QUICK_ACTION_SKILLDEX, {
                                 "................",
                                 ".######..######.",
                                 "#......##......#",
                                 "#.++++.##.++++.#",
                                 "#......##......#",
                                 "#.++++.##.++++.#",
                                 "#......##......#",
                                 "#.++++.##.++++.#",
                                 "#......##......#",
                                 "#.++++.##.++++.#",
                                 "#......##......#",
                                 "#......##......#",
                                 ".######..######.",
                                 ".......##.......",
                                 "................",
                                 "................",
                             } },
    { QUICK_ACTION_CRAFTING, {
                                 "................",
                                 "....#######.....",
                                 "...#########....",
                                 "...#########....",
                                 "....#######.....",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 ".......++.......",
                                 "......++++......",
                                 "................",
                             } },
    { QUICK_ACTION_RELOAD, {
                               ".......##.......",
                               "......####......",
                               ".....######.....",
                               ".....######.....",
                               ".....######.....",
                               ".....######.....",
                               "....########....",
                               "....########....",
                               "....+......+....",
                               "....+......+....",
                               "....+......+....",
                               "....+......+....",
                               "....+......+....",
                               "....+......+....",
                               "....++++++++....",
                               "................",
                           } },
    { QUICK_ACTION_SWAP_HANDS, {
                                   "................",
                                   "....#...........",
                                   "...##...........",
                                   "..############..",
                                   ".#############..",
                                   "..############..",
                                   "...##...........",
                                   "....#...........",
                                   "...........+....",
                                   "...........++...",
                                   "..++++++++++++..",
                                   "..+++++++++++++.",
                                   "..++++++++++++..",
                                   "...........++...",
                                   "...........+....",
                                   "................",
                               } },
    { QUICK_ACTION_SNEAK, {
                              "................",
                              "................",
                              "................",
                              "................",
                              "................",
                              "#..............#",
                              ".#............#.",
                              "..##........##..",
                              "....########....",
                              "..+..+.++.+..+..",
                              ".+..+..++..+..+.",
                              "....+..++..+....",
                              "................",
                              "................",
                              "................",
                              "................",
                          } },
    { QUICK_ACTION_HIGHLIGHT, {
                                  ".......##.......",
                                  ".......##.......",
                                  "..+....##....+..",
                                  "...+........+...",
                                  "....+..##..+....",
                                  "......####......",
                                  ".....######.....",
                                  "##..########..##",
                                  "##..########..##",
                                  ".....######.....",
                                  "......####......",
                                  "....+..##..+....",
                                  "...+........+...",
                                  "..+....##....+..",
                                  ".......##.......",
                                  ".......##.......",
                              } },
    { QUICK_ACTION_QUICKSAVE, {
                                  "################",
                                  "#.##########...#",
                                  "#.##########.#.#",
                                  "#.##########.#.#",
                                  "#.##########...#",
                                  "#..............#",
                                  "#..............#",
                                  "#.############.#",
                                  "#.#..........#.#",
                                  "#.#.++++++++.#.#",
                                  "#.#..........#.#",
                                  "#.#.++++++++.#.#",
                                  "#.#..........#.#",
                                  "#.############.#",
                                  "################",
                                  "................",
                              } },
    { QUICK_ACTION_MENU, {
                             "................",
                             "................",
                             "..############..",
                             "..############..",
                             "................",
                             "................",
                             "................",
                             "..############..",
                             "..############..",
                             "................",
                             "................",
                             "................",
                             "..############..",
                             "..############..",
                             "................",
                             "................",
                         } },
};

static constexpr int kThumbBarButtonCount = sizeof(kThumbBarButtons) / sizeof(kThumbBarButtons[0]);

// The drawn state packs two bits a button below bit 22.
static_assert(kThumbBarButtonCount <= 11, "too many thumb bar buttons");

struct ThumbBarLayout {
    bool shown;
    // The bar's rect on the screen, in screen pixels.
    SDL_Rect rect;
    // A button's size in game pixels, and in screen pixels.
    int buttonSize;
    float buttonScreenSize;
    int columns;
    int rows;
    // The game picture's rect on the screen, and its game pixels' size.
    SDL_Rect picture;
    float scale;
    bool inMargin;
};

static ThumbBarLayout gThumbBarLayout;

// Which buttons are shown, and the state the drawn picture was made for.
static bool gThumbBarVisible[kThumbBarButtonCount];
static unsigned int gThumbBarDrawnState = UINT_MAX;
static int gThumbBarDrawnButtonSize;
static Uint32 gThumbBarDrawnPaletteVersion;

static std::vector<unsigned char> gThumbBarPixels;
static std::vector<unsigned char> gThumbBarAlpha;
static int gThumbBarPixelsWidth;
static int gThumbBarPixelsHeight;

static SDL_Renderer* gThumbBarRenderer = nullptr;
static float gThumbBarDpi = 160.0f;
static SDL_Texture* gThumbBarTexture = nullptr;
static int gThumbBarTextureWidth;
static int gThumbBarTextureHeight;

// The finger that came down on a button, and the button.
static bool gThumbBarFingerDown = false;
static SDL_FingerID gThumbBarFingerId;
static int gThumbBarPressedButton = -1;
static bool gThumbBarFingerInside = false;
static int gThumbBarFingerX;
static int gThumbBarFingerY;

// The trackpad hint: when the map last appeared after the main menu.
static bool gTrackpadHintWasInGame = false;
static unsigned int gTrackpadHintStart = 0;
static SDL_Texture* gTrackpadHintTexture = nullptr;
static int gTrackpadHintWidth;
static int gTrackpadHintHeight;
static Uint32 gTrackpadHintPaletteVersion;

static bool thumbBarIsEnabled()
{
#if __ANDROID__
    if (controllerIsConnected()) {
        return false;
    }
#endif
    return compat_stricmp(settings.ui.thumb_bar.c_str(), "left") == 0
        || compat_stricmp(settings.ui.thumb_bar.c_str(), "right") == 0;
}

static bool thumbBarIsOnLeft()
{
    return compat_stricmp(settings.ui.thumb_bar.c_str(), "left") == 0;
}

static SDL_Palette* thumbBarPalette()
{
    return gSdlSurface != nullptr && gSdlSurface->format != nullptr ? gSdlSurface->format->palette : nullptr;
}

// The game picture on the screen, from the renderer's logical size.
static bool thumbBarGetPicture(SDL_Renderer* renderer, SDL_Rect* picture, float* scale)
{
    float scaleX;
    float scaleY;
    SDL_RenderGetScale(renderer, &scaleX, &scaleY);
    if (scaleX <= 0.0f) {
        return false;
    }

    SDL_Rect viewport;
    SDL_RenderGetViewport(renderer, &viewport);

    picture->x = static_cast<int>(viewport.x * scaleX);
    picture->y = static_cast<int>(viewport.y * scaleY);
    picture->w = static_cast<int>(screenGetWidth() * scaleX);
    picture->h = static_cast<int>(screenGetHeight() * scaleY);
    *scale = scaleX;
    return true;
}

static void thumbBarUpdateVisibility()
{
    bool map = quickActionsMapIsShown();
    bool inventory = gGameLoaded
        && (GameMode::getCurrentGameMode() & ~(GameMode::kCombat | GameMode::kPlayerTurn)) == GameMode::kInventory;

    for (int index = 0; index < kThumbBarButtonCount; index++) {
        gThumbBarVisible[index] = map
            || (inventory && kThumbBarButtons[index].action == QUICK_ACTION_INVENTORY);
    }

    if (inventory && !gThumbBarLayout.inMargin) {
        // Over the map the bar must stay clear of the 640 columns the
        // inventory window takes.
        int free = (gThumbBarLayout.picture.w - static_cast<int>(640 * gThumbBarLayout.scale)) / 2;
        if (gThumbBarLayout.rect.w > free) {
            std::fill(gThumbBarVisible, gThumbBarVisible + kThumbBarButtonCount, false);
        }
    }
}

static void thumbBarUpdateLayout(SDL_Renderer* renderer)
{
    ThumbBarLayout& layout = gThumbBarLayout;
    layout.shown = false;

    int outputWidth;
    int outputHeight;
    if (SDL_GetRendererOutputSize(renderer, &outputWidth, &outputHeight) != 0
        || !thumbBarGetPicture(renderer, &(layout.picture), &(layout.scale))) {
        return;
    }

    int buttonSize = static_cast<int>(THUMB_BAR_BUTTON_INCHES * gThumbBarDpi / layout.scale + 0.5f);
    buttonSize = std::clamp(buttonSize, THUMB_BAR_BUTTON_MIN, THUMB_BAR_BUTTON_MAX);

    const SDL_Rect& picture = layout.picture;
    int margin = thumbBarIsOnLeft() ? picture.x : outputWidth - (picture.x + picture.w);

    // In a margin the bar may take the screen's whole height; over the map,
    // the map's height above the interface bar.
    int columns;
    int rows;
    for (;;) {
        int marginButtons = static_cast<int>(margin / (buttonSize * layout.scale));
        int marginRows = static_cast<int>(outputHeight / (buttonSize * layout.scale));
        layout.inMargin = marginButtons >= 1 && marginButtons * marginRows >= kThumbBarButtonCount;

        int height = layout.inMargin
            ? outputHeight
            : static_cast<int>((screenGetHeight() - INTERFACE_BAR_HEIGHT) * layout.scale);
        rows = std::min(static_cast<int>(height / (buttonSize * layout.scale)), kThumbBarButtonCount);
        if (rows > 0) {
            columns = (kThumbBarButtonCount + rows - 1) / rows;
            rows = (kThumbBarButtonCount + columns - 1) / columns;
            if (!layout.inMargin || columns <= marginButtons) {
                break;
            }
        }

        if (buttonSize <= THUMB_BAR_BUTTON_MIN) {
            return;
        }
        buttonSize -= 4;
    }

    layout.buttonSize = buttonSize;
    layout.buttonScreenSize = buttonSize * layout.scale;
    layout.columns = columns;
    layout.rows = rows;
    layout.rect.w = static_cast<int>(columns * layout.buttonScreenSize);
    layout.rect.h = static_cast<int>(rows * layout.buttonScreenSize);

    if (layout.inMargin) {
        layout.rect.x = thumbBarIsOnLeft() ? (margin - layout.rect.w) / 2 : picture.x + picture.w + (margin - layout.rect.w) / 2;
        layout.rect.y = (outputHeight - layout.rect.h) / 2;
    } else {
        int mapHeight = static_cast<int>((screenGetHeight() - INTERFACE_BAR_HEIGHT) * layout.scale);
        layout.rect.x = thumbBarIsOnLeft() ? picture.x : picture.x + picture.w - layout.rect.w;
        layout.rect.y = picture.y + (mapHeight - layout.rect.h) / 2;
    }

    layout.shown = true;
}

// The button under a point on the screen, or -1. The first column is at the
// screen's edge, where the thumb rests.
static int thumbBarButtonAt(int x, int y)
{
    const ThumbBarLayout& layout = gThumbBarLayout;
    if (!layout.shown || !thumbBarIsEnabled()
        || x < layout.rect.x || x >= layout.rect.x + layout.rect.w
        || y < layout.rect.y || y >= layout.rect.y + layout.rect.h) {
        return -1;
    }

    int column = static_cast<int>((x - layout.rect.x) / layout.buttonScreenSize);
    int row = static_cast<int>((y - layout.rect.y) / layout.buttonScreenSize);
    if (!thumbBarIsOnLeft()) {
        column = layout.columns - 1 - column;
    }

    int index = column * layout.rows + row;
    if (index < 0 || index >= kThumbBarButtonCount || !gThumbBarVisible[index]) {
        return -1;
    }

    return index;
}

static void thumbBarFill(int x, int y, int width, int height, Color color, unsigned char alpha)
{
    for (int row = y; row < y + height; row++) {
        memset(gThumbBarPixels.data() + row * gThumbBarPixelsWidth + x, color, width);
        memset(gThumbBarAlpha.data() + row * gThumbBarPixelsWidth + x, alpha, width);
    }
}

// Draws text into the bar's pixels, ink where the font draws.
static void thumbBarDrawText(int x, int y, int width, const char* text, Color color)
{
    int lineHeight = fontGetLineHeight();
    std::vector<unsigned char> scratch(width * lineHeight, 0);
    fontDrawText(scratch.data(), text, width, width, color);

    for (int row = 0; row < lineHeight && y + row < gThumbBarPixelsHeight; row++) {
        for (int column = 0; column < width; column++) {
            unsigned char pixel = scratch[row * width + column];
            if (pixel != 0) {
                int offset = (y + row) * gThumbBarPixelsWidth + x + column;
                gThumbBarPixels[offset] = pixel;
                gThumbBarAlpha[offset] = THUMB_BAR_ALPHA_INK;
            }
        }
    }
}

static void thumbBarDrawButton(int index, int x, int y, int size, bool available, bool pressed, bool lit)
{
    const ThumbBarButton& button = kThumbBarButtons[index];

    Color face = pressed ? _colorTable[rgb555(0x5A5A48)] : _colorTable[rgb555(0x282820)];
    Color border = _colorTable[rgb555(0x707060)];
    Color ink;
    Color shade;
    if (!available) {
        ink = _colorTable[rgb555(0x585850)];
        shade = _colorTable[rgb555(0x404038)];
    } else if (lit) {
        ink = _colorTable[rgb555(0xFFFF80)];
        shade = _colorTable[rgb555(0xD0B040)];
    } else {
        ink = _colorTable[rgb555(0xE8D898)];
        shade = _colorTable[rgb555(0xA89858)];
    }

    // A pixel of gap around each button.
    x += 1;
    y += 1;
    size -= 2;

    thumbBarFill(x, y, size, size, face, THUMB_BAR_ALPHA_FACE);
    thumbBarFill(x, y, size, 1, border, THUMB_BAR_ALPHA_BORDER);
    thumbBarFill(x, y + size - 1, size, 1, border, THUMB_BAR_ALPHA_BORDER);
    thumbBarFill(x, y, 1, size, border, THUMB_BAR_ALPHA_BORDER);
    thumbBarFill(x + size - 1, y, 1, size, border, THUMB_BAR_ALPHA_BORDER);

    ScopedFont font(101);
    const char* label = quickActionGetLabel(button.action);
    int lineHeight = fontGetLineHeight();

    // The glyph's pixels are doubled when the button has room.
    int glyphScale = std::max(1, (size - lineHeight - 6) / THUMB_BAR_GLYPH_SIZE);
    int glyphSize = THUMB_BAR_GLYPH_SIZE * glyphScale;
    int glyphX = x + (size - glyphSize) / 2;
    int glyphY = y + std::max(2, (size - glyphSize - lineHeight - 2) / 2);

    for (int row = 0; row < THUMB_BAR_GLYPH_SIZE; row++) {
        for (int column = 0; column < THUMB_BAR_GLYPH_SIZE; column++) {
            char ch = button.glyph[row][column];
            if (ch == '#' || ch == '+') {
                thumbBarFill(glyphX + column * glyphScale, glyphY + row * glyphScale, glyphScale, glyphScale, ch == '#' ? ink : shade, THUMB_BAR_ALPHA_INK);
            }
        }
    }

    int labelWidth = std::min(fontGetStringWidth(label), size - 2);
    int labelY = std::min(glyphY + glyphSize + 2, y + size - lineHeight - 1);
    thumbBarDrawText(x + (size - labelWidth) / 2, labelY, labelWidth, label, ink);
}

static void thumbBarDraw(unsigned int state)
{
    const ThumbBarLayout& layout = gThumbBarLayout;
    int size = layout.buttonSize;

    gThumbBarPixelsWidth = layout.columns * size;
    gThumbBarPixelsHeight = layout.rows * size;
    gThumbBarPixels.assign(gThumbBarPixelsWidth * gThumbBarPixelsHeight, 0);
    gThumbBarAlpha.assign(gThumbBarPixelsWidth * gThumbBarPixelsHeight, 0);

    bool lit = quickActionsHighlightIsOn();
    for (int index = 0; index < kThumbBarButtonCount; index++) {
        if (!gThumbBarVisible[index]) {
            continue;
        }

        int column = index / layout.rows;
        int row = index % layout.rows;
        if (!thumbBarIsOnLeft()) {
            column = layout.columns - 1 - column;
        }

        QuickAction action = kThumbBarButtons[index].action;
        bool available = (state & (1u << index)) != 0;
        thumbBarDrawButton(index,
            column * size,
            row * size,
            size,
            available,
            index == gThumbBarPressedButton && gThumbBarFingerInside,
            action == QUICK_ACTION_HIGHLIGHT && lit);
    }
}

// Makes a texture of 8-bit game pixels through the game's palette, each
// pixel `factor` texture pixels wide, so a linear filter only blends edges.
static SDL_Texture* thumbBarMakeTexture(SDL_Renderer* renderer, SDL_Texture* texture, int* textureWidth, int* textureHeight, const unsigned char* pixels, const unsigned char* alpha, int width, int height, int factor)
{
    SDL_Palette* palette = thumbBarPalette();
    if (palette == nullptr || width <= 0 || height <= 0) {
        return texture;
    }

    int expandedWidth = width * factor;
    int expandedHeight = height * factor;
    if (texture == nullptr || *textureWidth != expandedWidth || *textureHeight != expandedHeight) {
        if (texture != nullptr) {
            SDL_DestroyTexture(texture);
        }
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, expandedWidth, expandedHeight);
        if (texture == nullptr) {
            return nullptr;
        }
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);
        *textureWidth = expandedWidth;
        *textureHeight = expandedHeight;
    }

    void* data;
    int pitch;
    if (SDL_LockTexture(texture, nullptr, &data, &pitch) != 0) {
        return texture;
    }

    for (int y = 0; y < expandedHeight; y++) {
        Uint32* row = reinterpret_cast<Uint32*>(static_cast<unsigned char*>(data) + y * pitch);
        for (int x = 0; x < expandedWidth; x++) {
            int offset = (y / factor) * width + x / factor;
            const SDL_Color& color = palette->colors[pixels[offset]];
            row[x] = static_cast<Uint32>(color.r) | static_cast<Uint32>(color.g) << 8 | static_cast<Uint32>(color.b) << 16 | static_cast<Uint32>(alpha[offset]) << 24;
        }
    }

    SDL_UnlockTexture(texture);
    return texture;
}

// Draws in screen pixels: the renderer's logical size scales and clips to
// the game picture, and the bar may sit outside it.
class ScopedScreenPixels {
public:
    ScopedScreenPixels(SDL_Renderer* renderer)
        : _renderer(renderer)
    {
        SDL_RenderGetScale(renderer, &_scaleX, &_scaleY);
        SDL_RenderGetViewport(renderer, &_viewport);
        SDL_RenderSetScale(renderer, 1.0f, 1.0f);
        SDL_RenderSetViewport(renderer, nullptr);
    }

    ~ScopedScreenPixels()
    {
        SDL_RenderSetScale(_renderer, _scaleX, _scaleY);
        SDL_RenderSetViewport(_renderer, &_viewport);
    }

private:
    SDL_Renderer* _renderer;
    float _scaleX;
    float _scaleY;
    SDL_Rect _viewport;
};

static void trackpadHintRender(SDL_Renderer* renderer)
{
    bool inGame = quickActionsMapIsShown();
    if (inGame && !gTrackpadHintWasInGame) {
        gTrackpadHintStart = getTicks();
    }
    if (gGameLoaded) {
        gTrackpadHintWasInGame = gTrackpadHintWasInGame || inGame;
    } else {
        gTrackpadHintWasInGame = false;
    }

    if (!inGame || gTrackpadHintStart == 0 || !touch_is_trackpad_mode() || SDL_GetNumTouchDevices() == 0) {
        return;
    }

    unsigned int elapsed = getTicksSince(gTrackpadHintStart);
    if (elapsed >= TRACKPAD_HINT_DURATION) {
        return;
    }

    float fade = elapsed > TRACKPAD_HINT_DURATION - TRACKPAD_HINT_FADE
        ? static_cast<float>(TRACKPAD_HINT_DURATION - elapsed) / TRACKPAD_HINT_FADE
        : 1.0f;

    SDL_Rect picture;
    float scale;
    if (!thumbBarGetPicture(renderer, &picture, &scale)) {
        return;
    }

    // The trackpad is the map: the picture above the interface bar, less
    // the bar where it lies over the map.
    SDL_Rect area = picture;
    area.h = static_cast<int>((screenGetHeight() - INTERFACE_BAR_HEIGHT) * scale);
    if (gThumbBarLayout.shown && !gThumbBarLayout.inMargin && thumbBarIsEnabled()) {
        area.w -= gThumbBarLayout.rect.w;
        if (thumbBarIsOnLeft()) {
            area.x += gThumbBarLayout.rect.w;
        }
    }

    Uint32 paletteVersion = thumbBarPalette() != nullptr ? thumbBarPalette()->version : 0;
    if (gTrackpadHintTexture == nullptr || gTrackpadHintPaletteVersion != paletteVersion) {
        static const char* kHint = "TRACKPAD: slide a finger to move the cursor, tap to click";
        ScopedFont font(101);
        int width = fontGetStringWidth(kHint) + 8;
        int height = fontGetLineHeight() + 6;

        std::vector<unsigned char> pixels(width * height, _colorTable[rgb555(0x282820)]);
        std::vector<unsigned char> alpha(width * height, THUMB_BAR_ALPHA_FACE);
        std::vector<unsigned char> text(width * height, 0);
        fontDrawText(text.data() + 3 * width + 4, kHint, width - 8, width, _colorTable[rgb555(0xE8D898)]);
        for (size_t index = 0; index < text.size(); index++) {
            if (text[index] != 0) {
                pixels[index] = text[index];
                alpha[index] = THUMB_BAR_ALPHA_INK;
            }
        }

        int factor = std::max(1, static_cast<int>(scale));
        gTrackpadHintTexture = thumbBarMakeTexture(renderer, gTrackpadHintTexture, &gTrackpadHintWidth, &gTrackpadHintHeight, pixels.data(), alpha.data(), width, height, factor);
        gTrackpadHintPaletteVersion = paletteVersion;
        if (gTrackpadHintTexture == nullptr) {
            return;
        }
    }

    Color borderColor = _colorTable[rgb555(0xE8D898)];
    SDL_Palette* palette = thumbBarPalette();
    SDL_Color border = palette != nullptr ? palette->colors[borderColor] : SDL_Color { 255, 255, 128, 255 };

    ScopedScreenPixels screenPixels(renderer);

    // The renderer's clear colour is its draw colour, so both go back after.
    Uint8 drawColor[4];
    SDL_BlendMode drawBlendMode;
    SDL_GetRenderDrawColor(renderer, &drawColor[0], &drawColor[1], &drawColor[2], &drawColor[3]);
    SDL_GetRenderDrawBlendMode(renderer, &drawBlendMode);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer, border.r, border.g, border.b, static_cast<Uint8>(90 * fade));
    int thickness = std::max(1, static_cast<int>(scale));
    for (int index = 0; index < thickness; index++) {
        SDL_Rect frame = { area.x + index, area.y + index, area.w - 2 * index, area.h - 2 * index };
        SDL_RenderDrawRect(renderer, &frame);
    }
    SDL_SetRenderDrawColor(renderer, drawColor[0], drawColor[1], drawColor[2], drawColor[3]);
    SDL_SetRenderDrawBlendMode(renderer, drawBlendMode);

    float hintScale = scale / std::max(1, static_cast<int>(scale));
    SDL_Rect hintRect;
    hintRect.w = static_cast<int>(gTrackpadHintWidth * hintScale);
    hintRect.h = static_cast<int>(gTrackpadHintHeight * hintScale);
    hintRect.x = area.x + (area.w - hintRect.w) / 2;
    hintRect.y = area.y + static_cast<int>(24 * scale);
    SDL_SetTextureAlphaMod(gTrackpadHintTexture, static_cast<Uint8>(255 * fade));
    SDL_RenderCopy(renderer, gTrackpadHintTexture, nullptr, &hintRect);
}

void thumbBarRendererReset()
{
    // SDL destroys these textures with their renderer.
    gThumbBarRenderer = nullptr;
    gThumbBarTexture = nullptr;
    gTrackpadHintTexture = nullptr;
    gThumbBarDrawnState = UINT_MAX;
    gThumbBarLayout.shown = false;
}

void thumbBarRender(SDL_Renderer* renderer)
{
    if (renderer != gThumbBarRenderer) {
        gThumbBarRenderer = renderer;

        // Asking for the density is a call into Java on Android.
        float dpi;
        gThumbBarDpi = 160.0f;
        if (gSdlWindow != nullptr && SDL_GetDisplayDPI(SDL_GetWindowDisplayIndex(gSdlWindow), &dpi, nullptr, nullptr) == 0 && dpi > 0.0f) {
            gThumbBarDpi = dpi;
        }
    }

    gThumbBarLayout.shown = false;
    if (thumbBarIsEnabled() && gGameLoaded) {
        thumbBarUpdateLayout(renderer);
        if (gThumbBarLayout.shown) {
            thumbBarUpdateVisibility();
        }
    }

    bool anyVisible = false;
    unsigned int state = 0;
    if (gThumbBarLayout.shown) {
        for (int index = 0; index < kThumbBarButtonCount; index++) {
            if (gThumbBarVisible[index]) {
                anyVisible = true;
                if (quickActionIsAvailable(kThumbBarButtons[index].action)) {
                    state |= 1u << index;
                }
                state |= 1u << (kThumbBarButtonCount + index);
            }
        }
    }

    if (!anyVisible) {
        gThumbBarLayout.shown = false;
        trackpadHintRender(renderer);
        return;
    }

    // What the picture depends on beyond the buttons' states: the pressed
    // button and the highlight toggle.
    if (gThumbBarPressedButton != -1 && gThumbBarFingerInside) {
        state |= (static_cast<unsigned int>(gThumbBarPressedButton) + 1) << 22;
    }
    if (quickActionsHighlightIsOn()) {
        state |= 1u << 27;
    }

    SDL_Palette* palette = thumbBarPalette();
    Uint32 paletteVersion = palette != nullptr ? palette->version : 0;
    if (gThumbBarTexture == nullptr
        || state != gThumbBarDrawnState
        || gThumbBarLayout.buttonSize != gThumbBarDrawnButtonSize
        || paletteVersion != gThumbBarDrawnPaletteVersion) {
        thumbBarDraw(state);

        int factor = std::max(1, static_cast<int>(gThumbBarLayout.scale));
        gThumbBarTexture = thumbBarMakeTexture(renderer, gThumbBarTexture, &gThumbBarTextureWidth, &gThumbBarTextureHeight, gThumbBarPixels.data(), gThumbBarAlpha.data(), gThumbBarPixelsWidth, gThumbBarPixelsHeight, factor);
        gThumbBarDrawnState = state;
        gThumbBarDrawnButtonSize = gThumbBarLayout.buttonSize;
        gThumbBarDrawnPaletteVersion = paletteVersion;
    }

    trackpadHintRender(renderer);

    if (gThumbBarTexture != nullptr) {
        ScopedScreenPixels screenPixels(renderer);
        SDL_RenderCopy(renderer, gThumbBarTexture, nullptr, &(gThumbBarLayout.rect));
    }
}

// A finger's place in screen pixels. SDL hands touch events over relative to
// the logical picture, clamped to it (its renderer's event watch), so the
// place in the window is taken from SDL's own record of the finger while it
// has one. SDL forgets a finger as it is lifted, so the bar's own finger
// keeps the place it last had, and any other is placed from the event, in
// the picture.
static void thumbBarGetFingerPosition(const SDL_TouchFingerEvent& finger, int* xPtr, int* yPtr)
{
    int outputWidth;
    int outputHeight;
    SDL_Rect picture;
    float scale;
    if (SDL_GetRendererOutputSize(gSdlRenderer, &outputWidth, &outputHeight) != 0
        || !thumbBarGetPicture(gSdlRenderer, &picture, &scale)) {
        *xPtr = -1;
        *yPtr = -1;
        return;
    }

    for (int index = 0; index < SDL_GetNumTouchFingers(finger.touchId); index++) {
        SDL_Finger* state = SDL_GetTouchFinger(finger.touchId, index);
        if (state != nullptr && state->id == finger.fingerId) {
            *xPtr = static_cast<int>(state->x * outputWidth);
            *yPtr = static_cast<int>(state->y * outputHeight);
            return;
        }
    }

    if (gThumbBarFingerDown && finger.fingerId == gThumbBarFingerId) {
        *xPtr = gThumbBarFingerX;
        *yPtr = gThumbBarFingerY;
        return;
    }

    *xPtr = picture.x + static_cast<int>(finger.x * picture.w);
    *yPtr = picture.y + static_cast<int>(finger.y * picture.h);
}

bool thumbBarHandleFingerEvent(const SDL_Event* event)
{
    const SDL_TouchFingerEvent& finger = event->tfinger;
    if (gSdlRenderer == nullptr) {
        return false;
    }

    int x;
    int y;
    thumbBarGetFingerPosition(finger, &x, &y);

    switch (event->type) {
    case SDL_FINGERDOWN: {
        if (gThumbBarFingerDown) {
            return false;
        }

        int index = thumbBarButtonAt(x, y);
        if (index == -1) {
            return false;
        }

        gThumbBarFingerDown = true;
        gThumbBarFingerId = finger.fingerId;
        gThumbBarPressedButton = index;
        gThumbBarFingerInside = true;
        gThumbBarFingerX = x;
        gThumbBarFingerY = y;
        return true;
    }
    case SDL_FINGERMOTION:
        if (!gThumbBarFingerDown || finger.fingerId != gThumbBarFingerId) {
            return false;
        }
        gThumbBarFingerInside = thumbBarButtonAt(x, y) == gThumbBarPressedButton;
        gThumbBarFingerX = x;
        gThumbBarFingerY = y;
        return true;
    case SDL_FINGERUP:
        if (!gThumbBarFingerDown || finger.fingerId != gThumbBarFingerId) {
            return false;
        }

        if (thumbBarButtonAt(x, y) == gThumbBarPressedButton) {
            QuickAction action = kThumbBarButtons[gThumbBarPressedButton].action;
            if (quickActionIsAvailable(action)) {
                hapticsPulse(HAPTIC_PULSE_BUTTON);
                quickActionRun(action);
            }
        }

        gThumbBarFingerDown = false;
        gThumbBarPressedButton = -1;
        gThumbBarFingerInside = false;
        return true;
    }

    return false;
}

} // namespace fallout
