#include "sfall_hero_appearance.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "art.h"
#include "color.h"
#include "content_config.h"
#include "critter.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "input.h"
#include "kb.h"
#include "memory.h"
#include "message.h"
#include "mouse.h"
#include "object.h"
#include "platform_compat.h"
#include "proto.h"
#include "sfall_global_vars.h"
#include "sfall_ini.h"
#include "stat.h"
#include "svga.h"
#include "text_font.h"
#include "tile.h"
#include "window_manager.h"
#include "xfile.h"

namespace fallout {

constexpr int kNoteWidth = 280;
constexpr int kNoteHeight = 168;
constexpr int kSelectWindowWidth = 484;
constexpr int kSelectWindowHeight = 230;

static int gHeroAppearanceMode = 0;
static bool gHeroAppearanceHasRaces = false;
static bool gHeroAppearanceHasStyles = false;

// Kept across the reset of the sfall global variables that a new game does.
static int gHeroAppearanceRace = 0;
static int gHeroAppearanceStyle = 0;

static void heroAppearanceMakePath(char* dest, size_t size, char sex, int race, int style, const char* extension)
{
    snprintf(dest, size, "Appearance\\h%cR%02dS%02d%s", sex, race, style, extension);
}

static bool heroAppearanceSetExists(char sex, int race, int style)
{
    char path[COMPAT_MAX_PATH];
    heroAppearanceMakePath(path, sizeof(path), sex, race, style, "");
    if (compat_access(path, 0) == 0) {
        return true;
    }

    heroAppearanceMakePath(path, sizeof(path), sex, race, style, ".dat");
    return compat_access(path, 0) == 0;
}

// Mounts the folder and the .dat file of a set, the folder first.
static bool heroAppearanceMount(char sex, int race, int style)
{
    char path[COMPAT_MAX_PATH];
    heroAppearanceMakePath(path, sizeof(path), sex, race, style, "");
    bool mounted = compat_is_dir(path) && xbaseOverlayOpen(path);

    heroAppearanceMakePath(path, sizeof(path), sex, race, style, ".dat");
    if (compat_access(path, 0) == 0 && xbaseOverlayOpen(path)) {
        mounted = true;
    }

    return mounted;
}

static void heroAppearanceRedrawDude()
{
    Rect rect;
    objectGetRect(gDude, &rect);
    tileWindowRefreshRect(&rect, gDude->elevation);
}

void heroAppearanceInit()
{
    gHeroAppearanceMode = 0;
    if (artGetHeroCritterBase() != 0) {
        configGetInt(&gContentConfig, CONTENT_CONFIG_CHARACTERS_SECTION, "hero_appearance", &gHeroAppearanceMode, 0);
    }

    if (gHeroAppearanceMode <= 0) {
        return;
    }

    gHeroAppearanceHasRaces = heroAppearanceSetExists('M', 1, 0) || heroAppearanceSetExists('F', 1, 0);
    gHeroAppearanceHasStyles = heroAppearanceSetExists('M', 0, 1) || heroAppearanceSetExists('F', 0, 1);
}

bool heroAppearanceIsEnabled()
{
    return gHeroAppearanceMode > 0;
}

bool heroAppearanceHidesFid()
{
    return gHeroAppearanceMode > 0 && gHeroAppearanceMode != 2;
}

bool heroAppearanceHasRaces()
{
    return gHeroAppearanceHasRaces;
}

bool heroAppearanceHasStyles()
{
    return gHeroAppearanceHasStyles;
}

int heroAppearanceGetRace()
{
    return gHeroAppearanceRace;
}

int heroAppearanceGetStyle()
{
    return gHeroAppearanceStyle;
}

void heroAppearanceSetCurrent(int race, int style)
{
    gHeroAppearanceRace = race;
    gHeroAppearanceStyle = style;
}

// LoadHeroDat. The cached art is always dropped here (sfall leaves it in a
// few of its calls, which can show the previous set's frames).
int heroAppearanceLoadArt(int race, int style)
{
    xbaseOverlayClose();
    artCacheFlush();

    char sex = critterGetStat(gDude, STAT_GENDER) == GENDER_FEMALE ? 'F' : 'M';
    if (!heroAppearanceMount(sex, race, style)) {
        return -1;
    }

    // A style is laid over its race's base set.
    if (style != 0) {
        heroAppearanceMount(sex, race, 0);
    }

    return 0;
}

void heroAppearanceStore()
{
    sfall_gl_vars_store("HAp_Race", gHeroAppearanceRace);
    sfall_gl_vars_store("HApStyle", gHeroAppearanceStyle);
}

// LoadHeroAppearance
void heroAppearanceApply()
{
    if (!heroAppearanceIsEnabled()) {
        return;
    }

    gHeroAppearanceRace = 0;
    gHeroAppearanceStyle = 0;
    sfall_gl_vars_fetch("HAp_Race", gHeroAppearanceRace);
    sfall_gl_vars_fetch("HApStyle", gHeroAppearanceStyle);

    heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle);
    gDude->fid = artHeroFid(gDude->fid);
    heroAppearanceRedrawDude();
}

void heroAppearanceOnNewGame()
{
    if (!heroAppearanceIsEnabled()) {
        return;
    }

    if (gHeroAppearanceRace > 0 || gHeroAppearanceStyle > 0) {
        heroAppearanceStore();
    }

    heroAppearanceApply();
}

void heroAppearanceReset()
{
    gHeroAppearanceRace = 0;
    gHeroAppearanceStyle = 0;
    heroAppearanceLoadArt(0, 0);
}

// 0x42DF5F LoadGCDAppearance
void heroAppearanceReadGcd(File* stream)
{
    if (!heroAppearanceIsEnabled()) {
        return;
    }

    gHeroAppearanceRace = 0;
    gHeroAppearanceStyle = 0;

    int value;
    if (fileReadInt32(stream, &value) != -1 && value >= 0 && value < 100) {
        gHeroAppearanceRace = value;
        if (fileReadInt32(stream, &value) != -1 && value >= 0 && value < 100) {
            gHeroAppearanceStyle = value;
        }
    }

    if (heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle) != 0) {
        gHeroAppearanceStyle = 0;
        if (heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle) != 0) {
            gHeroAppearanceRace = 0;
            heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle);
        }
    }

    _proto_dude_update_gender();
}

// 0x42E163 SaveGCDAppearance
void heroAppearanceWriteGcd(File* stream)
{
    if (!heroAppearanceIsEnabled()) {
        return;
    }

    if (fileWriteInt32(stream, gHeroAppearanceRace) != -1) {
        fileWriteInt32(stream, gHeroAppearanceStyle);
    }
}

// SetHeroRace
void heroAppearanceSetRace(int race)
{
    if (!heroAppearanceIsEnabled() || race == gHeroAppearanceRace) {
        return;
    }

    if (heroAppearanceLoadArt(race, 0) != 0) {
        if (race == 0) {
            gHeroAppearanceRace = 0;
            gHeroAppearanceStyle = 0;
        } else {
            heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle);
        }
    } else {
        gHeroAppearanceRace = race;
        gHeroAppearanceStyle = 0;
    }

    heroAppearanceStore();
    heroAppearanceRedrawDude();
}

// SetHeroStyle
void heroAppearanceSetStyle(int style)
{
    if (!heroAppearanceIsEnabled() || style == gHeroAppearanceStyle) {
        return;
    }

    if (heroAppearanceLoadArt(gHeroAppearanceRace, style) != 0) {
        if (gHeroAppearanceRace == 0 && style == 0) {
            gHeroAppearanceStyle = 0;
        } else {
            heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle);
        }
    } else {
        gHeroAppearanceStyle = style;
    }

    heroAppearanceStore();
    heroAppearanceRedrawDude();
}

void heroAppearanceGetText(HeroAppearanceText text, char* dest, size_t size)
{
    static const char* const kDefaults[] = { "Race", "Style", "Done" };
    static const char* const kTranslationKeys[] = {
        "translations.ini|AppearanceMod|RaceText",
        "translations.ini|AppearanceMod|StyleText",
        "translations.ini|AppearanceMod|DoneBtn",
    };

    snprintf(dest, size, "%s", kDefaults[text]);

    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s%s", gGameMsgPath, "AppIface.msg");

    MessageList messageList;
    bool found = false;
    if (messageListInit(&messageList)) {
        MessageListItem messageListItem;
        messageListItem.num = 100 + text;
        if (messageListLoad(&messageList, path) && messageListGetItem(&messageList, &messageListItem)) {
            snprintf(dest, size, "%s", messageListItem.text);
            found = true;
        }
        messageListFree(&messageList);
    }

    // Without the message file sfall takes the text from its translations.
    if (!found) {
        char translated[64];
        if (sfall_ini_get_string(kTranslationKeys[text], translated, sizeof(translated)) && translated[0] != '\0') {
            snprintf(dest, size, "%s", translated);
        }
    }
}

// DrawBody
void heroAppearanceDrawBody(int fid, int rotation, unsigned char* dest, int x, int y, int pitch)
{
    FrmImage frmImage;
    if (!frmImage.lock(FrmId(fid), 0, static_cast<Rotation>(rotation))) {
        return;
    }

    int width = frmImage.getWidth();
    int height = frmImage.getHeight();

    // sfall draws any frame about the box's centre, unclipped. A frame so
    // large that it would start above or left of the window is not drawn.
    if (width > 2 * (x + 35) || height > 2 * (y + 51)) {
        return;
    }

    blitBufferToBufferTrans(frmImage.getData(),
        width,
        height,
        width,
        dest + pitch * (y + 51 - height / 2) + x + 35 - width / 2,
        pitch);
}

// CreateWordWrapList. Fills in the offset every line starts at; the last one
// runs to the end of the text. False if the font is too wide to wrap at all.
static bool heroAppearanceWrapText(const char* text, int wrapWidth, std::vector<int>& lineOffsets)
{
    lineOffsets.assign(1, 0);

    if (fontGetMonospacedCharacterWidth() >= wrapWidth) {
        return false;
    }

    if (fontGetStringWidth(text) < wrapWidth) {
        return true;
    }

    int letterSpacing = fontGetLetterSpacing();
    int lineWidth = 0;
    int wordWidth = 0;
    int nextOffset = 0;

    for (int index = 0; text[index] != '\0';) {
        char ch = text[index++];

        int characterWidth = fontGetCharacterWidth(ch) + letterSpacing;
        lineWidth += characterWidth;
        wordWidth += characterWidth;

        if (lineWidth <= wrapWidth) {
            if (isspace(static_cast<unsigned char>(ch)) || ch == '-') {
                nextOffset = index;
                wordWidth = 0;
            }
        } else {
            if (isspace(static_cast<unsigned char>(ch))) {
                nextOffset = index;
                wordWidth = 0;
            }
            lineWidth = wordWidth;
            wordWidth = 0;
            lineOffsets.push_back(nextOffset);
        }
    }

    return true;
}

// DrawCharNote
void heroAppearanceDrawNote(bool isStyle, unsigned char* dest, int pitch, int x, int y, const unsigned char* background, int backgroundPitch)
{
    std::vector<unsigned char> pad(kNoteWidth * kNoteHeight);
    blitBufferToBuffer(background + backgroundPitch * y + x, kNoteWidth, kNoteHeight, backgroundPitch, pad.data(), kNoteWidth);

    // The picture and the text belong to the set and are not to be cached:
    // they change with it under one name.
    ArtPtr art(artLoad(isStyle ? "art\\skilldex\\AppStyle.frm" : "art\\skilldex\\AppRace.frm"));
    if (art.get() != nullptr) {
        int width = std::min(artGetWidth(art.get(), 0, ROTATION_NE), kNoteWidth - 136);
        int height = std::min(artGetHeight(art.get(), 0, ROTATION_NE), kNoteHeight - 37);
        blitBufferToBufferTrans(artGetFrameData(art.get(), 0, ROTATION_NE),
            width,
            height,
            artGetWidth(art.get(), 0, ROTATION_NE),
            pad.data() + kNoteWidth * 37 + 136,
            kNoteWidth);
    }

    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s%s", gGameMsgPath, isStyle ? "AppStyle.msg" : "AppRace.msg");

    MessageList messageList;
    if (messageListInit(&messageList)) {
        int oldFont = fontGetCurrent();

        if (messageListLoad(&messageList, path)) {
            MessageListItem messageListItem;

            messageListItem.num = 100;
            if (messageListGetItem(&messageList, &messageListItem)) {
                fontSetCurrent(102);
                fontDrawText(pad.data(), messageListItem.text, 265, kNoteWidth, COLOR_BLACK);

                int lineHeight = fontGetLineHeight();
                memset(pad.data() + kNoteWidth * lineHeight, COLOR_BLACK, 265);
                memset(pad.data() + kNoteWidth * (lineHeight + 1), COLOR_BLACK, 265);
            }

            messageListItem.num = 101;
            if (messageListGetItem(&messageList, &messageListItem)) {
                fontSetCurrent(101);

                const char* text = messageListItem.text;
                std::vector<int> lineOffsets;
                if (heroAppearanceWrapText(text, 160, lineOffsets)) {
                    int lineY = 43;
                    size_t lineCount = std::min<size_t>(lineOffsets.size(), 11);
                    for (size_t line = 0; line < lineCount && lineY + fontGetLineHeight() <= kNoteHeight; line++) {
                        std::string lineText(text + lineOffsets[line]);
                        if (line + 1 < lineOffsets.size() && lineOffsets[line + 1] > lineOffsets[line]) {
                            lineText.resize(lineOffsets[line + 1] - lineOffsets[line]);
                        }
                        fontDrawText(pad.data() + kNoteWidth * lineY, lineText.c_str(), kNoteWidth, kNoteWidth, COLOR_BLACK);
                        lineY += fontGetLineHeight() + 1;
                    }
                }
            }
        }

        fontSetCurrent(oldFont);
        messageListFree(&messageList);
    }

    blitBufferToBuffer(pad.data(), kNoteWidth, kNoteHeight, kNoteWidth, dest + pitch * y + x, pitch);
}

// HeroSelectWindow
void heroAppearanceSelectWindow(bool isStyle)
{
    if (!heroAppearanceIsEnabled()) {
        return;
    }

    FrmImage backgroundFrmImage;
    if (!backgroundFrmImage.lock(OBJ_TYPE_INTERFACE, "AppHeroWin.frm")
        || backgroundFrmImage.getWidth() < kSelectWindowWidth
        || backgroundFrmImage.getHeight() < kSelectWindowHeight) {
        debugPrint("\nApperanceMod: art\\intrface\\AppHeroWin.frm file not found.");
        return;
    }

    int win = windowCreate(screenGetWidth() / 2 - 242,
        (screenGetHeight() - 100) / 2 - 65,
        kSelectWindowWidth,
        kSelectWindowHeight,
        static_cast<ColorWithFlags>(100),
        WINDOW_MOVE_ON_TOP);
    if (win == -1) {
        return;
    }

    ScopedGameMode gm(GameMode::kHero);

    bool cursorWasHidden = cursorIsHidden();
    if (cursorWasHidden) {
        mouseShowCursor();
    }

    MouseCursorType oldCursor = gameMouseGetCursor();
    gameMouseSetCursor(MOUSE_CURSOR_ARROW);

    unsigned char* windowBuffer = windowGetBuffer(win);
    std::vector<unsigned char> background(kSelectWindowWidth * kSelectWindowHeight);
    blitBufferToBuffer(backgroundFrmImage.getData(), kSelectWindowWidth, kSelectWindowHeight, backgroundFrmImage.getWidth(), background.data(), kSelectWindowWidth);
    backgroundFrmImage.unlock();

    buttonCreateWithFrm(win, 115, 181, -1, -1, -1, KEY_RETURN, InterfaceFrameId::MainMenuButtonUp, InterfaceFrameId::MainMenuButtonDown, {}, BUTTON_FLAG_TRANSPARENT);
    buttonCreateWithFrm(win, 25, 84, -1, -1, -1, KEY_ARROW_DOWN, InterfaceFrameId::DialogDownButtonUp, InterfaceFrameId::DialogDownButtonDown, {}, BUTTON_FLAG_TRANSPARENT);
    buttonCreateWithFrm(win, 25, 59, -1, -1, -1, KEY_ARROW_UP, InterfaceFrameId::DialogUpButtonUp, InterfaceFrameId::DialogUpButtonDown, {}, BUTTON_FLAG_TRANSPARENT);

    int oldFont = fontGetCurrent();
    fontSetCurrent(103);

    char text[64];
    heroAppearanceGetText(isStyle ? HERO_APPEARANCE_TEXT_STYLE : HERO_APPEARANCE_TEXT_RACE, text, sizeof(text));
    int textWidth = fontGetStringWidth(text);
    fontDrawText(background.data() + kSelectWindowWidth * 10 + 92 - textWidth / 2, text, textWidth, kSelectWindowWidth, COLOR_DARK_YELLOW);

    heroAppearanceGetText(HERO_APPEARANCE_TEXT_DONE, text, sizeof(text));
    textWidth = fontGetStringWidth(text);
    fontDrawText(background.data() + kSelectWindowWidth * 185 + 80 - textWidth / 2, text, textWidth, kSelectWindowWidth, COLOR_DARK_YELLOW);

    memcpy(windowBuffer, background.data(), background.size());
    windowShow(win);

    // The figure wears nothing and holds nothing here.
    int bodyFid = FrmId(_art_vault_guy_num, ANIM_STAND, WeaponAnimation::None, ROTATION_NE).fid();

    // The race is shown in its base style.
    int race = gHeroAppearanceRace;
    int style = isStyle ? gHeroAppearanceStyle : 0;
    heroAppearanceLoadArt(race, style);

    int rotation = 0;
    bool noteChanged = true;
    unsigned int rotationTimestamp = 0;
    unsigned int redrawTimestamp = 0;

    for (;;) {
        sharedFpsLimiter.mark();

        unsigned int now = getTicks();
        if (getTicksBetween(now, rotationTimestamp) > kHeroAppearanceRotationDelay) {
            rotationTimestamp = now;
            rotation = (rotation + 1) % ROTATION_COUNT;
        }

        if (getTicksBetween(now, redrawTimestamp) > 60) {
            redrawTimestamp = now;

            blitBufferToBuffer(background.data() + kSelectWindowWidth * 53 + 66, 70, 102, kSelectWindowWidth, windowBuffer + kSelectWindowWidth * 53 + 66, kSelectWindowWidth);
            heroAppearanceDrawBody(bodyFid, rotation, windowBuffer, 66, 53, kSelectWindowWidth);

            if (noteChanged) {
                heroAppearanceDrawNote(isStyle, windowBuffer, kSelectWindowWidth, 190, 29, background.data(), kSelectWindowWidth);
                noteChanged = false;
            }

            windowRefresh(win);
        }

        int keyCode = inputGetInput();
        if (keyCode == KEY_ARROW_UP) {
            soundPlayFile("ib1p1xx1");

            if (isStyle) {
                if (style != 0) {
                    style--;
                    if (heroAppearanceLoadArt(race, style) != 0) {
                        style = 0;
                        heroAppearanceLoadArt(race, style);
                    }
                    noteChanged = true;
                }
            } else {
                if (race != 0) {
                    race--;
                    style = 0;
                    if (heroAppearanceLoadArt(race, style) != 0) {
                        race = 0;
                        heroAppearanceLoadArt(race, style);
                    }
                    noteChanged = true;
                }
            }
        } else if (keyCode == KEY_ARROW_DOWN) {
            soundPlayFile("ib1p1xx1");

            if (isStyle) {
                if (heroAppearanceLoadArt(race, style + 1) != 0) {
                    heroAppearanceLoadArt(race, style);
                } else {
                    style++;
                    noteChanged = true;
                }
            } else {
                if (heroAppearanceLoadArt(race + 1, 0) != 0) {
                    heroAppearanceLoadArt(race, style);
                } else {
                    race++;
                    style = 0;
                    noteChanged = true;
                }
            }
        } else if (keyCode == KEY_RETURN) {
            soundPlayFile("ib1p1xx1");

            // The style stays as it was if the race did not change.
            if (!isStyle && gHeroAppearanceRace == race) {
                style = gHeroAppearanceStyle;
            }
            gHeroAppearanceRace = race;
            gHeroAppearanceStyle = style;
            break;
        } else if (keyCode == KEY_ESCAPE || _game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            break;
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    heroAppearanceLoadArt(gHeroAppearanceRace, gHeroAppearanceStyle);
    heroAppearanceStore();

    windowDestroy(win);

    fontSetCurrent(oldFont);
    gameMouseSetCursor(oldCursor);

    if (cursorWasHidden) {
        mouseHideCursor();
    }
}

} // namespace fallout
