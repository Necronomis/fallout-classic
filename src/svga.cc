#include "svga.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

#include <SDL.h>

#if __ANDROID__
#include <jni.h>
#endif

#include "color.h"
#include "collection.h"
#include "config.h"
#include "debug.h"
#include "dinput.h"
#include "draw.h"
#include "game.h"
#include "interface.h"
#include "memory.h"
#include "mouse.h"
#include "movie.h"
#include "scan_unimplemented.h"
#include "settings.h"
#include "text_font.h"
#include "thumb_bar.h"
#include "tile.h"
#include "win32.h"
#include "window_manager.h"
#include "window_manager_private.h"

namespace fallout {

static bool createRenderer(int width, int height);
static void destroyRenderer();
static bool screenPickAutoResolution(int* widthPtr, int* heightPtr, int* scalePtr);

// Whether the picture is drawn at a whole-number scale only (auto_resolution).
static bool gScreenIntegerScale = false;

// The filter for a picture auto_resolution zooms to a scale that is not a
// whole number (auto_resolution_filter), or -1; and for the sharp filter the
// whole number below that scale.
static int gScreenZoomFilter = -1;
static int gScreenZoomPrescale = 1;

// The sharp filter's picture at gScreenZoomPrescale times the game's size.
static SDL_Texture* gSdlPrescaleTexture = nullptr;

// screen rect
Rect _scr_size;

// 0x6ACA18 scr_blit
void (*_scr_blit)(unsigned char* src, int src_pitch, int unused, int src_x, int src_y, int src_width, int src_height, int dest_x, int dest_y) = _GNW95_ShowRect;

// 0x6ACA1C zero_mem
void (*_zero_mem)() = nullptr;

SDL_Window* gSdlWindow = nullptr;
SDL_Surface* gSdlSurface = nullptr;
SDL_Renderer* gSdlRenderer = nullptr;
SDL_Texture* gSdlTexture = nullptr;
SDL_Surface* gSdlTextureSurface = nullptr;

// TODO: Remove once migration to update-render cycle is completed.
FpsLimiter sharedFpsLimiter;

// 0x4CAD08 init_mode_320_200
int _init_mode_320_200()
{
    return _GNW95_init_mode_ex(320, 200, 8);
}

// 0x4CAD40 init_mode_320_400
int _init_mode_320_400()
{
    return _GNW95_init_mode_ex(320, 400, 8);
}

// 0x4CAD5C init_mode_640_480_16
int _init_mode_640_480_16()
{
    return -1;
}

// 0x4CAD64 init_mode_640_480
int _init_mode_640_480()
{
    return _init_vesa_mode(640, 480);
}

// 0x4CAD94 init_mode_640_400
int _init_mode_640_400()
{
    return _init_vesa_mode(640, 400);
}

// 0x4CADA8 init_mode_800_600
int _init_mode_800_600()
{
    return _init_vesa_mode(800, 600);
}

// 0x4CADBC init_mode_1024_768
int _init_mode_1024_768()
{
    return _init_vesa_mode(1024, 768);
}

// 0x4CADD0 init_mode_1280_1024
int _init_mode_1280_1024()
{
    return _init_vesa_mode(1280, 1024);
}

// 0x4CADF8
void _get_start_mode_()
{
}

// 0x4CADFC zero_vid_mem
void _zero_vid_mem()
{
    if (_zero_mem) {
        _zero_mem();
    }
}

// 0x4CAE1C GNW95_init_mode_ex
int _GNW95_init_mode_ex(int width, int height, int bpp)
{
    width = settings.screen.resolution_x;
    height = settings.screen.resolution_y;
    int scale = settings.screen.scale;
    gScreenIntegerScale = false;
    gScreenZoomFilter = -1;
    gScreenZoomPrescale = 1;

    if (settings.screen.auto_resolution && screenPickAutoResolution(&width, &height, &scale)) {
        // Already in game pixels.
    } else if ((width / scale) < 640 || (height / scale) < 480) {
        // Only allow scaling if resulting game resolution is >= 640x480
        scale = 1;
    } else {
        width /= scale;
        height /= scale;
    }

    if (_GNW95_init_window(width, height, settings.screen.windowed, scale) == -1) {
        return -1;
    }

    if (directDrawInit(width, height, bpp) == -1) {
        return -1;
    }

    // macOS seems to require dequeuing NSApp events in order for window to
    // become visible. There is no concrete number of calls required to make
    // it happen. Sadly there is no particular event to watch for because SDL
    // marks window as shown immediately after creation (see
    // `SDL_FinishWindowCreation`).
    for (int i = 0; i < 10; i++) {
        SDL_PumpEvents();
    }

    _scr_size.left = 0;
    _scr_size.top = 0;
    _scr_size.right = width - 1;
    _scr_size.bottom = height - 1;

    _mouse_blit_trans = nullptr;
    _scr_blit = _GNW95_ShowRect;
    _zero_mem = _GNW95_zero_vid_mem;
    _mouse_blit = _GNW95_ShowRect;

    return 0;
}

// 0x4CAECC init_vesa_mode
int _init_vesa_mode(int width, int height)
{
    return _GNW95_init_mode_ex(width, height, 8);
}

// 0x4CAEDC GNW95_init_window
int _GNW95_init_window(int width, int height, WindowMode mode, int scale)
{
    Uint32 fullscreen = 0;
    if (mode == WindowMode::Fullscreen) {
        fullscreen = SDL_WINDOW_FULLSCREEN;
    } else if (mode == WindowMode::WindowedFullscreen) {
        fullscreen = SDL_WINDOW_FULLSCREEN_DESKTOP;
        SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    }

    if (gSdlWindow == nullptr) {
#ifdef _WIN32
        // Fallout Classic: SDL's OpenGL renderer ran at under 2 FPS on a
        // hybrid-graphics laptop where Direct3D 11 holds 60. The
        // SDL_RENDER_DRIVER environment variable still overrides this.
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11");

        Uint32 windowFlags = SDL_WINDOW_ALLOW_HIGHDPI;
#else
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengl");

        Uint32 windowFlags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI;
#endif

        // Fallout Classic: load behind the current chapter's window.
        if (collectionIsHandoff()) {
            windowFlags |= SDL_WINDOW_HIDDEN;
        }

        windowFlags |= fullscreen;

        gSdlWindow = SDL_CreateWindow(gProgramWindowTitle, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, width * scale, height * scale, windowFlags);

        if (gSdlWindow == nullptr) {
            return -1;
        }
    }
#if !__ANDROID__ && !(defined(__APPLE__) && TARGET_OS_IOS)
    else if (collectionIsInProcess()) {
        Uint32 currentMode = SDL_GetWindowFlags(gSdlWindow) & SDL_WINDOW_FULLSCREEN_DESKTOP;
        if (currentMode != fullscreen && SDL_SetWindowFullscreen(gSdlWindow, fullscreen) != 0) {
            debugPrint("Could not change chapter window mode: %s\n", SDL_GetError());
        }
        if (fullscreen == 0) {
            SDL_SetWindowSize(gSdlWindow, width * scale, height * scale);
        }
    }
#endif

    if (gSdlRenderer == nullptr && !createRenderer(width, height)) {
        destroyRenderer();
        SDL_DestroyWindow(gSdlWindow);
        gSdlWindow = nullptr;
        return -1;
    }

    return 0;
}

void screenReleaseChapterResources()
{
    directDrawFree();
    destroyRenderer();
}

// 0x4CAF9C GNW95_init_DirectDraw
int directDrawInit(int width, int height, int bpp)
{
    if (gSdlSurface != nullptr) {
        unsigned char* palette = directDrawGetPalette();
        directDrawFree();

        if (directDrawInit(width, height, bpp) == -1) {
            return -1;
        }

        directDrawSetPalette(palette);

        return 0;
    }

    gSdlSurface = SDL_CreateRGBSurface(0, width, height, bpp, 0, 0, 0, 0);
    if (gSdlSurface == nullptr || gSdlSurface->format->palette == nullptr) {
        directDrawFree();
        return -1;
    }

    SDL_Color colors[256];
    for (int index = 0; index < 256; index++) {
        colors[index].r = index;
        colors[index].g = index;
        colors[index].b = index;
        colors[index].a = 255;
    }

    SDL_SetPaletteColors(gSdlSurface->format->palette, colors, 0, 256);

    return 0;
}

// 0x4CB1B0 GNW95_reset_mode
void directDrawFree()
{
    if (gSdlSurface != nullptr) {
        SDL_FreeSurface(gSdlSurface);
        gSdlSurface = nullptr;
    }
}

// 0x4CB310 GNW95_SetPaletteEntries
void directDrawSetPaletteInRange(unsigned char* palette, int start, int count)
{
    if (gSdlSurface != nullptr && gSdlSurface->format->palette != nullptr) {
        SDL_Color colors[256];

        if (count != 0) {
            for (int index = 0; index < count; index++) {
                colors[index].r = palette[index * 3] << 2;
                colors[index].g = palette[index * 3 + 1] << 2;
                colors[index].b = palette[index * 3 + 2] << 2;
                colors[index].a = 255;
            }
        }

        SDL_SetPaletteColors(gSdlSurface->format->palette, colors, start, count);
        SDL_BlitSurface(gSdlSurface, nullptr, gSdlTextureSurface, nullptr);
    }
}

// 0x4CB568 GNW95_SetPalette
void directDrawSetPalette(unsigned char* palette)
{
    if (gSdlSurface != nullptr && gSdlSurface->format->palette != nullptr) {
        SDL_Color colors[256];

        for (int index = 0; index < 256; index++) {
            colors[index].r = palette[index * 3] << 2;
            colors[index].g = palette[index * 3 + 1] << 2;
            colors[index].b = palette[index * 3 + 2] << 2;
            colors[index].a = 255;
        }

        SDL_SetPaletteColors(gSdlSurface->format->palette, colors, 0, 256);
        SDL_BlitSurface(gSdlSurface, nullptr, gSdlTextureSurface, nullptr);
    }
}

// 0x4CB68C GNW95_GetPalette
unsigned char* directDrawGetPalette()
{
    // 0x6ACA24
    static unsigned char palette[768];

    if (gSdlSurface != nullptr && gSdlSurface->format->palette != nullptr) {
        SDL_Color* colors = gSdlSurface->format->palette->colors;

        for (int index = 0; index < 256; index++) {
            SDL_Color* color = &(colors[index]);
            palette[index * 3] = color->r >> 2;
            palette[index * 3 + 1] = color->g >> 2;
            palette[index * 3 + 2] = color->b >> 2;
        }
    }

    return palette;
}

// 0x4CB850 GNW95_ShowRect
void _GNW95_ShowRect(unsigned char* src, int srcPitch, int unused, int srcX, int srcY, int srcWidth, int srcHeight, int destX, int destY)
{
    (void)unused;

    blitBufferToBuffer(src + srcPitch * srcY + srcX, srcWidth, srcHeight, srcPitch, (unsigned char*)gSdlSurface->pixels + gSdlSurface->pitch * destY + destX, gSdlSurface->pitch);

    SDL_Rect srcRect;
    srcRect.x = destX;
    srcRect.y = destY;
    srcRect.w = srcWidth;
    srcRect.h = srcHeight;

    SDL_Rect destRect;
    destRect.x = destX;
    destRect.y = destY;
    SDL_BlitSurface(gSdlSurface, &srcRect, gSdlTextureSurface, &destRect);
}

// Clears drawing surface.
//
// 0x4CBBC8 GNW95_zero_vid_mem
void _GNW95_zero_vid_mem()
{
    if (!gProgramIsActive) {
        return;
    }

    unsigned char* surface = (unsigned char*)gSdlSurface->pixels;
    for (int y = 0; y < gSdlSurface->h; y++) {
        memset(surface, 0, gSdlSurface->w);
        surface += gSdlSurface->pitch;
    }

    SDL_BlitSurface(gSdlSurface, nullptr, gSdlTextureSurface, nullptr);
}

int screenGetWidth()
{
    // TODO: Make it on par with _xres;
    return rectGetWidth(&_scr_size);
}

int screenGetHeight()
{
    // TODO: Make it on par with _yres.
    return rectGetHeight(&_scr_size);
}

int screenGetVisibleHeight()
{
    int windowBottomMargin = 0;

    if (!settings.ui.iface_bar_mode) {
        windowBottomMargin = INTERFACE_BAR_HEIGHT;
    }
    return screenGetHeight() - windowBottomMargin;
}

// returns true if the game is running in fullscreen mode, false otherwise (including windowed fullscreen mode)
bool screenIsExclusiveFullscreen()
{
    Uint32 flags = SDL_GetWindowFlags(gSdlWindow);
    return (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN;
}

static bool createRenderer(int width, int height)
{
    gSdlRenderer = SDL_CreateRenderer(gSdlWindow, -1, 0);
    if (gSdlRenderer == nullptr) {
        return false;
    }

    if (SDL_RenderSetLogicalSize(gSdlRenderer, width, height) != 0) {
        return false;
    }

    if (gScreenIntegerScale && SDL_RenderSetIntegerScale(gSdlRenderer, SDL_TRUE) != 0) {
        return false;
    }

    gSdlTexture = SDL_CreateTexture(gSdlRenderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, width, height);
    if (gSdlTexture == nullptr) {
        return false;
    }

    Uint32 format;
    if (SDL_QueryTexture(gSdlTexture, &format, nullptr, nullptr, nullptr) != 0) {
        return false;
    }

    // The sharp filter draws the picture with nearest at the whole number
    // below its scale, then with linear the rest of the way, so every game
    // pixel is the same size and only its edges blend. Without render
    // targets it falls back to linear.
    if (gScreenZoomFilter == 2 && gScreenZoomPrescale > 1) {
        gSdlPrescaleTexture = SDL_CreateTexture(gSdlRenderer, format, SDL_TEXTUREACCESS_TARGET, width * gScreenZoomPrescale, height * gScreenZoomPrescale);
        if (gSdlPrescaleTexture != nullptr) {
            SDL_SetTextureScaleMode(gSdlTexture, SDL_ScaleModeNearest);
            SDL_SetTextureScaleMode(gSdlPrescaleTexture, SDL_ScaleModeLinear);
        } else {
            SDL_SetTextureScaleMode(gSdlTexture, SDL_ScaleModeLinear);
        }
    } else if (gScreenZoomFilter != -1) {
        SDL_SetTextureScaleMode(gSdlTexture, gScreenZoomFilter == 0 ? SDL_ScaleModeNearest : SDL_ScaleModeLinear);
    }

    gSdlTextureSurface = SDL_CreateRGBSurfaceWithFormat(0, width, height, SDL_BITSPERPIXEL(format), format);
    if (gSdlTextureSurface == nullptr) {
        return false;
    }

    return true;
}

static void destroyRenderer()
{
    thumbBarRendererReset();
    if (gSdlTextureSurface != nullptr) {
        SDL_FreeSurface(gSdlTextureSurface);
        gSdlTextureSurface = nullptr;
    }

    if (gSdlPrescaleTexture != nullptr) {
        SDL_DestroyTexture(gSdlPrescaleTexture);
        gSdlPrescaleTexture = nullptr;
    }

    if (gSdlTexture != nullptr) {
        SDL_DestroyTexture(gSdlTexture);
        gSdlTexture = nullptr;
    }

    if (gSdlRenderer != nullptr) {
        SDL_DestroyRenderer(gSdlRenderer);
        gSdlRenderer = nullptr;
    }
}

#if __ANDROID__
// The display cutout's insets in pixels (left, top, right, bottom), from
// MainActivity.getSafeInsets; all zero when there is none.
static void androidGetSafeInsets(int insets[4])
{
    std::fill(insets, insets + 4, 0);

    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (env == nullptr || activity == nullptr) {
        return;
    }

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID method = env->GetMethodID(activityClass, "getSafeInsets", "()[I");
    if (method != nullptr) {
        jintArray array = static_cast<jintArray>(env->CallObjectMethod(activity, method));
        if (array != nullptr && env->GetArrayLength(array) == 4) {
            jint values[4];
            env->GetIntArrayRegion(array, 0, 4, values);
            std::copy(values, values + 4, insets);
        }
        env->DeleteLocalRef(array);
    }

    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }

    env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
}
#endif

// Fallout Classic: [screen] auto_resolution. The game's 640x480 screens need
// 480 lines, so the scale is the largest whole number that keeps at least
// 480 (and 640 columns), and the width is what the display's shape gives at
// that scale: a wide phone shows more map. Every game pixel is then the same
// whole number of screen pixels, which keeps the picture sharp; the few
// screen pixels left over by the division stay black at the edges. A display
// under 640x480 still gets 480 lines (or 640 columns), drawn smaller and so
// not sharp.
//
// auto_resolution_zoom draws the game that much larger than the whole-number
// scale (fewer game lines), down to 480 lines and 640 columns at most; the
// scale is then not a whole number and auto_resolution_filter says how the
// picture is filtered.
static bool screenPickAutoResolution(int* widthPtr, int* heightPtr, int* scalePtr)
{
    SDL_DisplayMode mode;
    if (SDL_GetDesktopDisplayMode(0, &mode) != 0 || mode.w <= 0 || mode.h <= 0) {
        return false;
    }

    int screenWidth = mode.w;
    int screenHeight = mode.h;

#if __ANDROID__
    // The picture is centred, so keeping it clear of a cutout on one edge
    // takes the same margin on the opposite edge.
    int insets[4];
    androidGetSafeInsets(insets);
    screenWidth -= 2 * std::max(insets[0], insets[2]);
    screenHeight -= 2 * std::max(insets[1], insets[3]);
#endif

    if (screenWidth <= 0 || screenHeight <= 0) {
        return false;
    }

    int scale = std::max(screenHeight / 480, 1);
    while (scale > 1 && screenWidth / scale < 640) {
        scale--;
    }

    int zoom = settings.screen.auto_resolution_zoom;
    int width = screenWidth * 100 / (scale * zoom);
    int height = screenHeight * 100 / (scale * zoom);
    bool whole = zoom == 100;

    if (width < 640 || height < 480) {
        if (screenWidth * 480 >= screenHeight * 640) {
            width = 480 * screenWidth / screenHeight;
            height = 480;
        } else {
            width = 640;
            height = 640 * screenHeight / screenWidth;
        }
        whole = false;
    }

    gScreenIntegerScale = whole;
    gScreenZoomFilter = -1;
    gScreenZoomPrescale = 1;
    if (!whole && screenWidth >= width && screenHeight >= height) {
        gScreenZoomFilter = settings.screen.auto_resolution_filter;
        gScreenZoomPrescale = std::min(screenWidth / width, screenHeight / height);
    }

    debugPrint("Auto resolution: %dx%d at scale %d, zoom %d%%, filter %d for a %dx%d display.\n", width, height, scale, zoom, gScreenZoomFilter, mode.w, mode.h);

    *widthPtr = width;
    *heightPtr = height;
    *scalePtr = scale;

    return true;
}

void handleWindowSizeChanged()
{
    movieHandleRendererReset();
    destroyRenderer();
    if (createRenderer(screenGetWidth(), screenGetHeight())) {
        // Repaint the newly created texture surface, just as on a window expose.
        windowRefreshAll(&_scr_size);
    }
    mouseDeviceRefreshWindowMapping();
}

void renderFpsCounter()
{
    if (!settings.debug.show_fps || gSdlSurface == nullptr || gSdlTextureSurface == nullptr) {
        return;
    }

    static unsigned int sampleStartTicks = 0;
    static int sampleFrames = 0;
    static double fps = 0.0;

    unsigned int now = SDL_GetTicks();
    if (sampleStartTicks == 0) {
        sampleStartTicks = now;
    }

    sampleFrames++;

    unsigned int elapsed = now - sampleStartTicks;
    if (elapsed >= 500) {
        fps = sampleFrames * 1000.0 / elapsed;
        sampleFrames = 0;
        sampleStartTicks = now;
    }

    char text[32];
    snprintf(text, sizeof(text), "FPS: %.1f", fps);

    ScopedFont font(101);

    constexpr int kPadding = 2;
    int textWidth = fontGetStringWidth(text);
    int textHeight = fontGetLineHeight();
    int width = textWidth + kPadding * 2;
    int height = textHeight + kPadding * 2;

    if (width > gSdlSurface->w) {
        width = gSdlSurface->w;
    }

    if (height > gSdlSurface->h) {
        height = gSdlSurface->h;
    }

    bufferFill(static_cast<unsigned char*>(gSdlSurface->pixels), width, height, gSdlSurface->pitch, COLOR_BLACK);
    if (width > kPadding * 2 && height > kPadding * 2) {
        fontDrawText(static_cast<unsigned char*>(gSdlSurface->pixels) + gSdlSurface->pitch * kPadding + kPadding, text, width - kPadding * 2, gSdlSurface->pitch, COLOR_LIGHT_GREY);
    }

    SDL_Rect rect;
    rect.x = 0;
    rect.y = 0;
    rect.w = width;
    rect.h = height;
    SDL_BlitSurface(gSdlSurface, &rect, gSdlTextureSurface, &rect);
}

void renderPresent()
{
    SDL_UpdateTexture(gSdlTexture, nullptr, gSdlTextureSurface->pixels, gSdlTextureSurface->pitch);
    if (gSdlPrescaleTexture != nullptr) {
        SDL_SetRenderTarget(gSdlRenderer, gSdlPrescaleTexture);
        SDL_RenderCopy(gSdlRenderer, gSdlTexture, nullptr, nullptr);
        SDL_SetRenderTarget(gSdlRenderer, nullptr);
        SDL_RenderClear(gSdlRenderer);
        SDL_RenderCopy(gSdlRenderer, gSdlPrescaleTexture, nullptr, nullptr);
    } else {
        SDL_RenderClear(gSdlRenderer);
        SDL_RenderCopy(gSdlRenderer, gSdlTexture, nullptr, nullptr);
    }
    // render movie SDL texture if present
    movieRenderDirectOverlay();
    thumbBarRender(gSdlRenderer);
    SDL_RenderPresent(gSdlRenderer);
}

} // namespace fallout
