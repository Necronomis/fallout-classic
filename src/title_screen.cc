#include "title_screen.h"

#include <string.h>

#include <string>
#include <vector>

#include "art.h"
#include "collection.h"
#include "color.h"
#include "credits.h"
#include "draw.h"
#include "game_sound.h"
#include "input.h"
#include "kb.h"
#include "mouse.h"
#include "palette.h"
#include "svga.h"
#include "text_font.h"
#include "window_manager.h"

namespace fallout {

namespace {

// Layout for the 960x540 logical screen every chapter runs at; centred if the
// screen is bigger.
constexpr int kLayoutWidth = 960;
constexpr int kLayoutHeight = 540;
constexpr int kPreviewX = 40;
constexpr int kPreviewY = 128;
constexpr int kPreviewWidth = 480;
constexpr int kPreviewHeight = 270;
constexpr int kListX = 572;
constexpr int kListY = 128;
constexpr int kRowHeight = 52;
// Credits and Quit share the last row, side by side.
constexpr int kFooterGap = 8;
constexpr int kFooterWidth = 180;
constexpr int kNameFont = 104;
constexpr int kTextFont = 101;

struct Row {
    std::string id; // empty for Quit, "credits" for Credits
    std::string name;
    std::string when;
    std::string blurb;
    FrmImage preview;
    Rect hit;
};

const std::vector<Row>* gInputRows = nullptr;
int gTappedRow = -1;
int gWindow = -1;
unsigned char* gBuffer = nullptr;
int gWidth = 0;
int gHeight = 0;
int gOriginX = 0;
int gOriginY = 0;
std::vector<unsigned char> gBackground;
FrmImage gButtonUp;
FrmImage gButtonDown;

void blit(const FrmImage& image, int x, int y, bool transparent)
{
    if (!image.isLocked()) return;
    int width = image.getWidth();
    int height = image.getHeight();
    if (x < 0 || y < 0 || x + width > gWidth || y + height > gHeight) return;
    unsigned char* dest = gBuffer + y * gWidth + x;
    if (transparent) {
        blitBufferToBufferTrans(image.getData(), width, height, width, dest, gWidth);
    } else {
        blitBufferToBuffer(image.getData(), width, height, width, dest, gWidth);
    }
}

void drawText(const std::string& text, int x, int y, int font, int color)
{
    int oldFont = fontGetCurrent();
    fontSetCurrent(font);
    if (y >= 0 && y + fontGetLineHeight() <= gHeight && x >= 0 && x < gWidth) {
        fontDrawText(gBuffer + y * gWidth + x, text.c_str(), gWidth - x, gWidth, static_cast<ColorWithFlags>(color));
    }
    fontSetCurrent(oldFont);
}

// Word-wraps into lines no wider than maxWidth pixels in the given font.
std::vector<std::string> wrap(const std::string& text, int font, int maxWidth)
{
    int oldFont = fontGetCurrent();
    fontSetCurrent(font);
    std::vector<std::string> lines;
    std::string line;
    size_t start = 0;
    while (start < text.size()) {
        size_t space = text.find(' ', start);
        std::string word = text.substr(start, space == std::string::npos ? std::string::npos : space - start);
        std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && fontGetStringWidth(candidate.c_str()) > maxWidth) {
            lines.push_back(line);
            line = word;
        } else {
            line = candidate;
        }
        if (space == std::string::npos) break;
        start = space + 1;
    }
    if (!line.empty()) lines.push_back(line);
    fontSetCurrent(oldFont);
    return lines;
}

void draw(const std::vector<Row>& rows, int selected, int pressed)
{
    memcpy(gBuffer, gBackground.data(), gBackground.size());

    const Row& current = rows[selected];
    blit(current.preview, gOriginX + kPreviewX, gOriginY + kPreviewY, false);

    if (!current.id.empty() && !current.blurb.empty()) {
        int y = gOriginY + kPreviewY + kPreviewHeight + 16;
        drawText(current.name, gOriginX + kPreviewX, y, kNameFont, COLOR_YELLOW_2);
        y += 30;
        for (const std::string& line : wrap(current.blurb, kTextFont, kPreviewWidth)) {
            drawText(line, gOriginX + kPreviewX, y, kTextFont, COLOR_LIGHT_GREEN_3);
            y += 13;
        }
    }

    for (size_t index = 0; index < rows.size(); index++) {
        const Row& row = rows[index];
        int x = row.hit.left;
        int y = row.hit.top;
        blit(static_cast<int>(index) == pressed ? gButtonDown : gButtonUp, x, y + 2, true);
        int nameColor = static_cast<int>(index) == selected ? COLOR_WHITE : COLOR_YELLOW_2;
        drawText(row.name, x + 40, y + 4, kNameFont, nameColor);
        if (!row.when.empty()) {
            drawText(row.when, x + 40, y + 32, kTextFont, COLOR_LIGHT_GREEN_3);
        }
    }

    windowRefresh(gWindow);
}

int rowAt(const std::vector<Row>& rows, int x, int y)
{
    for (size_t index = 0; index < rows.size(); index++) {
        const Rect& r = rows[index].hit;
        if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) return static_cast<int>(index);
    }
    return -1;
}

} // namespace

bool titleScreenHandleTap(int x, int y)
{
    if (gInputRows == nullptr) {
        return false;
    }

    gTappedRow = rowAt(*gInputRows, x, y);
    return true;
}

void titleScreenRun()
{
    gWidth = screenGetWidth();
    gHeight = screenGetHeight();
    gOriginX = gWidth > kLayoutWidth ? (gWidth - kLayoutWidth) / 2 : 0;
    gOriginY = gHeight > kLayoutHeight ? (gHeight - kLayoutHeight) / 2 : 0;

    colorPaletteLoad("color.pal");
    gWindow = windowCreate(0, 0, gWidth, gHeight, static_cast<ColorWithFlags>(0), WINDOW_MOVE_ON_TOP);
    if (gWindow == -1) return;
    gBuffer = windowGetBuffer(gWindow);

    FrmImage background;
    memset(gBuffer, 0, gWidth * gHeight);
    if (background.lock("art\\fc\\title_bg.png")) {
        blit(background, gOriginX, gOriginY, false);
    }
    gBackground.assign(gBuffer, gBuffer + gWidth * gHeight);
    background.unlock();

    gButtonUp.lock(InterfaceFrameId::MainMenuButtonUp);
    gButtonDown.lock(InterfaceFrameId::MainMenuButtonDown);

    std::vector<Row> rows(collectionChapters().size() + 2);
    for (size_t index = 0; index < collectionChapters().size(); index++) {
        const CollectionChapter& chapter = collectionChapters()[index];
        Row& row = rows[index];
        row.id = chapter.id;
        row.name = chapter.name;
        row.when = chapter.when;
        row.blurb = chapter.blurb;
        std::string thumb = "art\\fc\\thumb_" + chapter.id + ".png";
        row.preview.lock(thumb.c_str());
    }
    Row& credits = rows[rows.size() - 2];
    credits.id = "credits";
    credits.name = "CREDITS";
    credits.preview.lock("art\\fc\\thumb_title.png");
    Row& quit = rows.back();
    quit.name = "QUIT";
    quit.preview.lock("art\\fc\\thumb_title.png");

    size_t chapterCount = rows.size() - 2;
    for (size_t index = 0; index < chapterCount; index++) {
        int y = gOriginY + kListY + static_cast<int>(index) * kRowHeight;
        rows[index].hit = { gOriginX + kListX, y, gOriginX + kListX + 360, y + kRowHeight - 8 };
    }
    int footerY = gOriginY + kListY + static_cast<int>(chapterCount) * kRowHeight + kFooterGap;
    credits.hit = { gOriginX + kListX, footerY, gOriginX + kListX + kFooterWidth - 8, footerY + kRowHeight - 16 };
    quit.hit = { gOriginX + kListX + kFooterWidth, footerY, gOriginX + kListX + 2 * kFooterWidth - 8, footerY + kRowHeight - 16 };

    if (!backgoundSoundIsPlaying()) {
        _gsound_background_play_level_music("07desert", GameSoundReadLimitMode::LimitBefore);
    }

    int selected = 0;
    std::string last = collectionLastChapter();
    for (size_t index = 0; index + 2 < rows.size(); index++) {
        if (rows[index].id == last) selected = static_cast<int>(index);
    }
    draw(rows, selected, -1);
    paletteFadeTo(_cmap);
    mouseShowCursor();

    // Hover only selects when the mouse moves, so a pointer resting on the
    // list does not fight the keyboard.
    int lastMouseX = 0;
    int lastMouseY = 0;
    mouseGetPositionInWindow(gWindow, &lastMouseX, &lastMouseY);

    while (true) {
        sharedFpsLimiter.mark();
        gTappedRow = -1;
        gInputRows = &rows;
        int key = inputGetInput();
        gInputRows = nullptr;

        int mouseX = 0;
        int mouseY = 0;
        mouseGetPositionInWindow(gWindow, &mouseX, &mouseY);
        int hovered = rowAt(rows, mouseX, mouseY);
        MouseButtonEvent mouse = mouseGetEvent();

        bool mouseMoved = mouseX != lastMouseX || mouseY != lastMouseY;
        lastMouseX = mouseX;
        lastMouseY = mouseY;

        int chosen = gTappedRow;
        if (mouseMoved && hovered != -1 && hovered != selected) {
            selected = hovered;
            draw(rows, selected, -1);
        }
        if (hovered != -1 && (mouse & MouseButtonEvent::LeftButtonDown) != MouseButtonEvent::None) {
            draw(rows, selected, hovered);
        }
        if (hovered != -1 && (mouse & MouseButtonEvent::LeftButtonUp) != MouseButtonEvent::None) {
            chosen = hovered;
        }

        if (key == KEY_ARROW_UP && selected > 0) {
            draw(rows, --selected, -1);
        } else if (key == KEY_ARROW_DOWN && selected + 1 < static_cast<int>(rows.size())) {
            draw(rows, ++selected, -1);
        } else if (key == KEY_RETURN) {
            chosen = selected;
        } else if (key >= '1' && key < '1' + static_cast<int>(rows.size()) - 2) {
            chosen = key - '1';
        } else if (collectionHostGone()) {
            // Nothing can be started without the host.
            break;
        } else if (key == KEY_ESCAPE) {
            chosen = static_cast<int>(rows.size()) - 1;
        }

        if (chosen != -1) {
            soundPlayFile("nmselec1");
            draw(rows, chosen, chosen);
            mouseHideCursor();
            paletteFadeTo(gPaletteBlack);

            if (rows[chosen].id.empty()) {
                collectionQuit();
                break;
            }

            if (rows[chosen].id == "credits") {
                creditsOpen("fc_credits.txt", InterfaceFrameId::Invalid, false);
                colorPaletteLoad("color.pal");
                draw(rows, chosen, -1);
                paletteFadeTo(_cmap);
                mouseShowCursor();
                continue;
            }

            collectionRememberChapter(rows[chosen].id);
            if (collectionSwitchTo(rows[chosen].id)) {
                break;
            }
            selected = chosen;
            draw(rows, selected, -1);
            paletteFadeTo(_cmap);
            mouseShowCursor();
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    for (Row& row : rows) row.preview.unlock();
    gButtonUp.unlock();
    gButtonDown.unlock();
    windowDestroy(gWindow);
    gWindow = -1;
    backgroundSoundDelete();
}

} // namespace fallout
