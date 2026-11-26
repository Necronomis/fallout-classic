#include "dialog.h"

#include <string.h>

#include <algorithm>

#include "color.h"
#include "datafile.h"
#include "draw.h"
#include "game.h"
#include "geometry.h"
#include "input.h"
#include "kb.h"
#include "memory_manager.h"
#include "mouse.h"
#include "mouse_manager.h"
#include "movie.h"
#include "platform_compat.h"
#include "svga.h"
#include "text_font.h"
#include "window.h"
#include "window_manager.h"
#include "window_manager_private.h"

namespace fallout {

// 0x501623
const float flt_501623 = 31.0;

// 0x501627
const float flt_501627 = 31.0;

// 0x5184B4 tods
int _tods = -1;

// 0x5184B8 topDialogLine
int _topDialogLine = 0;

// 0x5184BC topDialogReply
int _topDialogReply = 0;

// 0x5184E4 replyWinDrawCallback
DialogFunc1* _replyWinDrawCallback = nullptr;

// 0x5184E8 optionsWinDrawCallback
DialogFunc2* _optionsWinDrawCallback = nullptr;

// 0x5184EC defaultBorderX
int gDialogBorderX = 7;

// 0x5184F0 defaultBorderY
int gDialogBorderY = 7;

// 0x5184F4 defaultSpacing
int gDialogOptionSpacing = 5;

// 0x5184F8 replyRGBset
int _replyRGBset = 0;

// 0x5184FC optionRGBset
int _optionRGBset = 0;

// 0x518500 exitDialog
int _exitDialog = 0;

// 0x518504 inDialog
int _inDialog = 0;

// 0x518508 mediaFlag
int _mediaFlag = 2;

// 0x56DAE0 dialog
STRUCT_56DAE0 _dialog[4];

// Reply flags.
//
// 0x56DB60 defaultOption
short word_56DB60;

// 0x56DB78
//
// The flags a new reply takes. The 1998 exe reads this but never sets it
// (sayReplyFlags sets the option flags, as sayOptionFlags does), so replies
// are always aligned left.
static short gDialogReplyFlags;

// 0x56DB64 w_option_win
int dword_56DB64;

// 0x56DB68 h_option_win
int dword_56DB68;

// 0x56DB6C x_option_win
int dword_56DB6C;

// 0x56DB70 y_option_win
int dword_56DB70;

// 0x56DB74 pcx_option_win
char* off_56DB74;

// 0x56DB7C
int dword_56DB7C;

// 0x56DB80 heightFrom
int dword_56DB80;

// 0x56DB84
int dword_56DB84;

// 0x56DB88
int dword_56DB88;

// 0x56DB8C
char* off_56DB8C;

// 0x56DB90 replyPlaying
int _replyPlaying;

// 0x56DB94 replyWin
int _replyWin = -1;

// 0x56DB98 replyG
int gDialogReplyColorG;

// 0x56DB9C replyB
int gDialogReplyColorB;

// 0x56DBA4 optionG
int gDialogOptionColorG;

// 0x56DBA8 replyR
int gDialogReplyColorR;

// 0x56DBAC optionB
int gDialogOptionColorB;

// 0x56DBB0 optionR
int gDialogOptionColorR;

// 0x56DBB4 downButton
int _downButton;

// 0x56DBB8
int dword_56DBB8;

// 0x56DBBC
int dword_56DBBC;

// 0x56DBC0
char* off_56DBC0;

// 0x56DBC4
char* off_56DBC4;

// 0x56DBC8
char* off_56DBC8;

// 0x56DBCC
char* off_56DBCC;

// 0x56DBD0 replyTitleDefault
char* gDialogReplyTitle;

// 0x56DBD4 upButton
int _upButton;

// 0x56DBD8
int dword_56DBD8;

// 0x56DBDC
int dword_56DBDC;

// 0x56DBE0 mem
char* off_56DBE0;

// 0x56DBE4
char* off_56DBE4;

// 0x56DBE8
char* off_56DBE8;

// 0x56DBEC
char* off_56DBEC;

// The program waiting in dialogGo and where it resumes.
static Program* gDialogWaitingProgram = nullptr;
static int gDialogWaitingInstructionPointer;

static char* dialogCopyString(const char* string);
static int dialogGetInput();
static int dialogCreateReplyWindow(const char* title, const char* text, int yPosition, bool show, int flags);
static int dialogRun();

// Adds a reply to the dialog being built and makes it the one options are
// added to. A reply without a name also becomes the reply shown next, which
// is how an option's procedure moves the dialog on. The reply keeps the title
// and font set at this moment.
//
// 0x42F178
static void _replyAddNew(const char* name, const char* text)
{
    STRUCT_56DAE0* dialog = &(_dialog[_tods]);
    int replyIndex = dialog->field_8;
    dialog->field_C = replyIndex;

    if (dialog->field_4 == nullptr) {
        dialog->field_4 = (STRUCT_56DAE0_FIELD_4*)internal_malloc_safe(sizeof(STRUCT_56DAE0_FIELD_4), __FILE__, __LINE__); // "..\\int\\DIALOG.C", 752
        dialog->field_8 = 1;
    } else {
        dialog->field_8++;
        dialog->field_4 = (STRUCT_56DAE0_FIELD_4*)internal_realloc_safe(dialog->field_4, sizeof(STRUCT_56DAE0_FIELD_4) * dialog->field_8, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 757
    }

    STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[replyIndex]);
    reply->field_4 = dialogCopyString(name);
    if (name == nullptr) {
        dialog->field_10 = replyIndex;
    }
    reply->field_8 = dialogCopyString(text);
    reply->field_C = nullptr;
    reply->field_14 = 0;
    reply->field_10 = 0;
    reply->field_18 = windowGetFont();
    reply->field_1A = gDialogReplyFlags;
    reply->field_0 = dialogCopyString(gDialogReplyTitle);
}

// 0x42F434 getReply
STRUCT_56DAE0_FIELD_4* _getReply()
{
    STRUCT_56DAE0_FIELD_4* v0;
    STRUCT_56DAE0_FIELD_4_FIELD_C* v1;

    v0 = &(_dialog[_tods].field_4[_dialog[_tods].field_C]);
    if (v0->field_C == nullptr) {
        v0->field_14 = 1;
        v1 = (STRUCT_56DAE0_FIELD_4_FIELD_C*)internal_malloc_safe(sizeof(STRUCT_56DAE0_FIELD_4_FIELD_C), __FILE__, __LINE__); // "..\\int\\DIALOG.C", 789
    } else {
        v0->field_14++;
        v1 = (STRUCT_56DAE0_FIELD_4_FIELD_C*)internal_realloc_safe(v0->field_C, sizeof(STRUCT_56DAE0_FIELD_4_FIELD_C) * v0->field_14, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 793
    }
    v0->field_C = v1;

    return v0;
}

// 0x42F4C0 replyAddOption
void _replyAddOption(const char* a1, const char* a2, int a3)
{
    STRUCT_56DAE0_FIELD_4* v18;
    int v17;
    char* v14;
    char* v15;

    v18 = _getReply();
    v17 = v18->field_14 - 1;
    v18->field_C[v17].kind = 2;

    if (a1 != nullptr) {
        v14 = (char*)internal_malloc_safe(strlen(a1) + 1, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 805
        strcpy(v14, a1);
        v18->field_C[v17].field_0 = v14;
    } else {
        v18->field_C[v17].field_0 = nullptr;
    }

    if (a2 != nullptr) {
        v15 = (char*)internal_malloc_safe(strlen(a2) + 1, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 810
        strcpy(v15, a2);
        v18->field_C[v17].string = v15;
    } else {
        v18->field_C[v17].string = nullptr;
    }

    v18->field_C[v17].field_18 = windowGetFont();
    v18->field_C[v17].field_1A = word_56DB60;
    v18->field_C[v17].field_14 = a3;
}

// 0x42F624 replyAddOptionProc
void _replyAddOptionProc(const char* a1, int a2, int a3)
{
    STRUCT_56DAE0_FIELD_4* v5;
    int v13;
    char* v11;

    v5 = _getReply();
    v13 = v5->field_14 - 1;

    v5->field_C[v13].kind = 1;

    if (a1 != nullptr) {
        v11 = (char*)internal_malloc_safe(strlen(a1) + 1, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 830
        strcpy(v11, a1);
        v5->field_C[v13].field_0 = v11;
    } else {
        v5->field_C[v13].field_0 = nullptr;
    }

    v5->field_C[v13].proc = a2;

    v5->field_C[v13].field_18 = windowGetFont();
    v5->field_C[v13].field_1A = word_56DB60;
    v5->field_C[v13].field_14 = a3;
}

// 0x42F714 optionFree
void _optionFree(STRUCT_56DAE0_FIELD_4_FIELD_C* a1)
{
    if (a1->field_0 != nullptr) {
        internal_free_safe(a1->field_0, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 844
    }

    if (a1->kind == 2) {
        if (a1->string != nullptr) {
            internal_free_safe(a1->string, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 846
        }
    }
}

// 0x42F754 replyFree
void _replyFree()
{
    int i;
    int j;
    STRUCT_56DAE0* ptr;
    STRUCT_56DAE0_FIELD_4* v6;

    ptr = &(_dialog[_tods]);
    for (i = 0; i < ptr->field_8; i++) {
        v6 = &(_dialog[_tods].field_4[i]);

        if (v6->field_C != nullptr) {
            for (j = 0; j < v6->field_14; j++) {
                _optionFree(&(v6->field_C[j]));
            }

            internal_free_safe(v6->field_C, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 857
        }

        if (v6->field_8 != nullptr) {
            internal_free_safe(v6->field_8, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 860
        }

        if (v6->field_4 != nullptr) {
            internal_free_safe(v6->field_4, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 862
        }

        if (v6->field_0 != nullptr) {
            internal_free_safe(v6->field_0, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 864
        }
    }

    if (ptr->field_4 != nullptr) {
        internal_free_safe(ptr->field_4, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 867
    }
}

// 0x42FB94 endDialog
int _endDialog()
{
    if (_tods == -1) {
        return -1;
    }

    _topDialogReply = _dialog[_tods].field_10;
    _replyFree();

    if (gDialogReplyTitle != nullptr) {
        internal_free_safe(gDialogReplyTitle, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 986
        gDialogReplyTitle = nullptr;
    }

    --_tods;

    return 0;
}

// 0x42FC70 printLine
void _printLine(int win, char** strings, int strings_num, int a4, int a5, int a6, int a7, ColorWithFlags color, TextAlignment textAlignment)
{
    int i;
    int v11;

    for (i = 0; i < strings_num; i++) {
        v11 = a7 + i * fontGetLineHeight();
        windowPrintBuf(win, strings[i], strlen(strings[i]), a4, a5 + a7, a6, v11, color, textAlignment);
    }
}

// 0x42FCF0 printStr
void _printStr(int win, char* a2, int a3, int a4, int a5, int a6, ColorWithFlags color, TextAlignment textAlignment, int a9)
{
    char** strings;
    int strings_num;

    strings = windowWordWrap(a2, a3, 0, &strings_num);
    _printLine(win, strings, strings_num, a3, a4, a5, a6, color, textAlignment);
    windowFreeWordList(strings, strings_num);
}

// 0x430104 abortReply
int _abortReply(int a1)
{
    int result;
    int y;
    int x;

    if (_replyPlaying == 2) {
        return _moviePlaying() == 0;
    } else if (_replyPlaying == 3) {
        return 1;
    }

    result = 1;
    if (a1) {
        if (_replyWin != -1) {
            if ((mouseGetEvent() & MouseButtonEvent::LeftButtonUp) == MouseButtonEvent::None) {
                result = 0;
            } else {
                mouseGetPosition(&x, &y);

                if (windowGetAtPoint(x, y) != _replyWin) {
                    result = 0;
                }
            }
        }
    }
    return result;
}

// 0x430180 endReply
void _endReply()
{
    if (_replyPlaying != 2) {
        if (_replyPlaying == 1) {
            if (!(_mediaFlag & 2) && _replyWin != -1) {
                windowDestroy(_replyWin);
                _replyWin = -1;
            }
        } else if (_replyPlaying != 3 && _replyWin != -1) {
            windowDestroy(_replyWin);
            _replyWin = -1;
        }
    }
}

// 0x4301E8 drawStr
void _drawStr(int win, char* str, int font, int width, int height, int left, int top, ColorWithFlags color, TextAlignment textAlignment, int a10)
{
    int old_font;
    Rect rect;

    old_font = windowGetFont();
    windowSetFont(font);

    _printStr(win, str, width, height, left, top, color, textAlignment, a10);

    rect.left = left;
    rect.top = top;
    rect.right = width + left;
    rect.bottom = height + top;
    windowRefreshRect(win, &rect);
    windowSetFont(old_font);
}

// 0x430D40 dialogStart
int _dialogStart(Program* a1)
{
    STRUCT_56DAE0* ptr;

    if (_tods == 3) {
        return 1;
    }

    _tods++;

    ptr = &(_dialog[_tods]);
    ptr->field_0 = a1;
    ptr->field_4 = nullptr;
    ptr->field_8 = 0;
    ptr->field_C = -1;
    ptr->field_10 = -1;
    ptr->field_14 = 1;
    ptr->field_18 = 1;

    return 0;
}

// 0x430DB8 dialogRestart
int _dialogRestart()
{
    if (_tods == -1) {
        return 1;
    }

    _dialog[_tods].field_10 = 0;

    return 0;
}

// 0x430DE4 dialogGotoReply
int _dialogGotoReply(const char* a1)
{
    STRUCT_56DAE0* ptr;
    STRUCT_56DAE0_FIELD_4* v5;
    int i;

    if (_tods == -1) {
        return 1;
    }

    if (a1 != nullptr) {
        ptr = &(_dialog[_tods]);
        for (i = 0; i < ptr->field_8; i++) {
            v5 = &(ptr->field_4[i]);
            if (v5->field_4 != nullptr && compat_stricmp(v5->field_4, a1) == 0) {
                ptr->field_10 = i;
                return 0;
            }
        }

        return 1;
    }

    _dialog[_tods].field_10 = 0;

    return 0;
}

// 0x430E84 dialogTitle
int dialogSetReplyTitle(const char* a1)
{
    if (gDialogReplyTitle != nullptr) {
        internal_free_safe(gDialogReplyTitle, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2561
    }

    if (a1 != nullptr) {
        gDialogReplyTitle = (char*)internal_malloc_safe(strlen(a1) + 1, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2564
        strcpy(gDialogReplyTitle, a1);
    } else {
        gDialogReplyTitle = nullptr;
    }

    return 0;
}

// 0x430EFC dialogReply
int _dialogReply(const char* a1, const char* a2)
{
    if (_tods == -1) {
        return 1;
    }

    _replyAddNew(a1, a2);

    return 0;
}

// 0x430F04 dialogOption
int _dialogOption(const char* a1, const char* a2)
{
    if (_tods == -1 || _dialog[_tods].field_C == -1) {
        return 1;
    }

    _replyAddOption(a1, a2, 0);

    return 0;
}

// 0x430F38 dialogOptionProc
int _dialogOptionProc(const char* a1, int a2)
{
    if (_tods == -1 || _dialog[_tods].field_C == -1) {
        return 1;
    }

    _replyAddOptionProc(a1, a2, 0);

    return 0;
}

// Shows |text| under |title| in a window until it is clicked or, with a
// timeout, until that many seconds have passed.
//
// 0x430FD4 dialogMessage
int dialogMessage(const char* a1, const char* a2, int timeout)
{
    // CE: The original turns on window buffering (0x4D6558) for the time the
    // window is up. The screen here is presented once a frame anyway.
    unsigned int start = getTicks();
    int win = dialogCreateReplyWindow(a1, a2, -1, true, gDialogReplyFlags);
    if (win != -1) {
        bool timedOut = false;
        while (true) {
            dialogGetInput();

            if ((timeout != 0 && (getTicks() - start) / 1000 > static_cast<unsigned int>(timeout))
                || _game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
                timedOut = true;
                break;
            }

            if ((mouseGetEvent() & MouseButtonEvent::LeftButtonUp) != MouseButtonEvent::None) {
                int x;
                int y;
                mouseGetPosition(&x, &y);
                if (windowGetAtPoint(x, y) == win) {
                    break;
                }
            }
        }

        while (dialogGetInput() != -1 && !timedOut) {
        }

        windowDestroy(win);
    }

    return 0;
}

// 0x431088 dialogGo
int dialogGo(int a1)
{
    if (_tods == -1) {
        return -1;
    }

    bool cursorWasHidden = cursorIsHidden();
    mouseManagerHideMouse();

    STRUCT_56DAE0* dialog = &(_dialog[_tods]);
    Program* program = dialog->field_0;

    // A procedure an option runs cannot end the dialog it was picked in.
    if (dialog->field_18 != 1) {
        _win_debug("Error, can't call sayEnd inside of option target procedure");
        return -1;
    }

    if (a1 != -1) {
        int replyIndex = a1 >> 16;
        int line = a1 & 0xFFFF;
        if (replyIndex < 0 || replyIndex >= dialog->field_8) {
            _endDialog();
            return -1;
        }

        STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[replyIndex]);
        if (reply->field_14 != 0 && line >= reply->field_14) {
            _endDialog();
            return -1;
        }

        dialog->field_10 = replyIndex;
        reply->field_10 = line;
    }

    // CE: The script waits in its sayend. Procedures called into it
    // meanwhile - hooks, button procedures, the option picked - have to run
    // now, which the flag set around the wait would put off.
    int childCallFlag = program->flags & PROGRAM_FLAG_CHILD_CALL;
    program->flags &= ~PROGRAM_FLAG_CHILD_CALL;

    // An option's procedure may run a dialog of its own inside this one.
    Program* outerWaitingProgram = gDialogWaitingProgram;
    int outerWaitingInstructionPointer = gDialogWaitingInstructionPointer;
    gDialogWaitingProgram = program;
    gDialogWaitingInstructionPointer = program->instructionPointer;

    int level = _tods;
    int rc = dialogRun();

    gDialogWaitingProgram = outerWaitingProgram;
    gDialogWaitingInstructionPointer = outerWaitingInstructionPointer;
    program->flags |= childCallFlag;

    // A procedure run while the dialog waited may have ended it already.
    if (_tods < level || _endDialog() != 0) {
        rc = -1;
    }

    if (cursorWasHidden) {
        mouseManagerHideMouse();
    }

    return rc;
}

// Whether |program| waits in its sayend. Such a program is not given time by
// the scheduler: it would run on from behind the dialog it is still in.
bool dialogIsWaitingProgram(Program* program)
{
    return gDialogWaitingProgram != nullptr && gDialogWaitingProgram == program;
}

static char* dialogCopyString(const char* string)
{
    if (string == nullptr) {
        return nullptr;
    }

    char* copy = (char*)internal_malloc_safe(strlen(string) + 1, __FILE__, __LINE__);
    strcpy(copy, string);
    return copy;
}

// The palette color of a reply or option background. Scripts give the
// components as numbers from 0 to 1; anything beyond is held to that range.
static Color dialogGetColor(int r, int g, int b)
{
    return _colorTable[std::clamp(b, 0, 31) | (std::clamp(g, 0, 31) << 5) | (std::clamp(r, 0, 31) << 10)];
}

static TextAlignment dialogGetTextAlignment(int flags)
{
    TextAlignment textAlignment = static_cast<TextAlignment>(flags & 0x03);
    return textAlignmentIsValid(textAlignment) ? textAlignment : TEXT_ALIGNMENT_LEFT;
}

// CE: Whether a window |width| wide has room for text in the current font.
// Scripts set the width and the border; the word wrap cannot break a line
// narrower than a character.
static bool dialogWidthFitsText(int width)
{
    return width - 2 * gDialogBorderX >= fontGetMonospacedCharacterWidth();
}

// The number of lines |text| takes in |width| with the current font.
static int dialogCountLines(char* text, int width)
{
    int lines;
    char** strings = windowWordWrap(text, width, 0, &lines);
    windowFreeWordList(strings, lines);
    return lines;
}

// Runs what window buttons queued on the waiting program: a button calls its
// procedure by leaving it to be run next, and nothing else runs the program
// while it waits.
static void dialogRunQueuedProcedures(Program* program)
{
    jmp_buf env;
    memcpy(env, program->env, sizeof(env));

    for (int steps = 0; steps < 1000000; steps++) {
        if (program->instructionPointer == gDialogWaitingInstructionPointer
            || program->exited
            || (program->flags & (PROGRAM_FLAG_EXITED | PROGRAM_FLAG_FATAL_ERROR)) != 0) {
            break;
        }

        programInterpret(program, 1);
    }

    memcpy(program->env, env, sizeof(env));
}

// CE: One pass of the original's input loops (get_input). The screen is
// presented here, and button procedures queued on the waiting script run.
static int dialogGetInput()
{
    sharedFpsLimiter.mark();

    int keyCode = _getInput();

    if (gDialogWaitingProgram != nullptr) {
        dialogRunQueuedProcedures(gDialogWaitingProgram);
    }

    renderPresent();
    sharedFpsLimiter.throttle();

    return keyCode;
}

// Creates a dialog window with the picture |backgroundFileName| stretched
// over it, or filled with |color| and, unless a reply color is set, framed.
//
// 0x42F858
static int dialogCreateWindow(int x, int y, int width, int height, Color color, char* backgroundFileName)
{
    if (width <= 0 || height <= 0) {
        return -1;
    }

    int win = windowCreate(x, y, width, height, color, WINDOW_TRANSPARENT | WINDOW_MOVE_ON_TOP | WINDOW_USE_DEFAULTS);
    if (win == -1) {
        return -1;
    }

    unsigned char* data = nullptr;
    int dataWidth;
    int dataHeight;
    if (backgroundFileName != nullptr) {
        data = datafileRead(backgroundFileName, &dataWidth, &dataHeight);
    }

    if (data != nullptr) {
        _fillBuf3x3(data, dataWidth, dataHeight, windowGetBuffer(win), windowGetWidth(win), windowGetHeight(win));
        internal_free_safe(data, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 878
    } else {
        windowFill(win, 0, 0, width, height, color);
        if (!_replyRGBset) {
            windowDrawBorder(win);
        }
    }

    return win;
}

// Creates the window of a reply: the title centered on top, two lines above
// the text. Returns -1 when there is neither (the original returns 0).
//
// 0x42F928
static int dialogCreateReplyWindow(const char* title, const char* text, int yPosition, bool show, int flags)
{
    // CE: The original takes the size of the script window system's video
    // mode (0x4B9048, 0x4B9050), which is the screen's; here that mode stays
    // 640x480 whatever the screen is.
    int screenWidth = screenGetWidth();
    int screenHeight = screenGetHeight();
    ColorWithFlags color = scriptWindowGetTextColor() | scriptWindowGetTextFlags();

    if (text == nullptr && title == nullptr) {
        return -1;
    }

    int width = dword_56DB7C != 0 ? dword_56DB7C : screenWidth * 300 / 640;
    if (text != nullptr && !dialogWidthFitsText(width)) {
        return -1;
    }

    int titleLines = 0;
    int height = 0;
    if (dword_56DB80 != 0) {
        height = dword_56DB80;
        if (title != nullptr) {
            titleLines = 2;
        }
    } else {
        if (text != nullptr) {
            height += fontGetLineHeight() * dialogCountLines(const_cast<char*>(text), width - 2 * gDialogBorderX) + 2 * gDialogBorderY;
        }

        if (title != nullptr) {
            titleLines = 2;
            height += 2 * fontGetLineHeight();
        }
    }

    if (height == 0) {
        return -1;
    }

    int y;
    if (dword_56DB88 != 0) {
        y = dword_56DB88;
    } else if (yPosition == -1) {
        y = std::max(screenHeight / 2 - height / 2, 0);
    } else {
        y = yPosition * screenHeight / 480;
    }

    int x = dword_56DB84 != 0 ? dword_56DB84 : std::max(screenWidth / 2 - width / 2, 0);

    Color backgroundColor = _replyRGBset
        ? dialogGetColor(gDialogReplyColorR, gDialogReplyColorG, gDialogReplyColorB)
        : COLOR_DARK_GREY;
    int win = dialogCreateWindow(x, y, width, height, backgroundColor, off_56DB8C);
    if (win == -1) {
        return -1;
    }

    if (_replyWinDrawCallback != nullptr) {
        _replyWinDrawCallback(win);
    }

    if (title != nullptr) {
        windowDrawText(win, title, 0, (width - fontGetStringWidth(title)) / 2, gDialogBorderY, color);
    }

    if (text != nullptr) {
        windowWrapLine(win,
            const_cast<char*>(text),
            width - 2 * gDialogBorderX,
            height,
            gDialogBorderX,
            fontGetLineHeight() * titleLines + gDialogBorderY,
            color,
            dialogGetTextAlignment(flags));
    }

    if (show) {
        windowShow(win);
        windowRefresh(win);
    }

    return win;
}

// Paints the options of the current reply from |firstOption| on, as many as
// fit, and records where each is. Returns the number painted.
//
// 0x42FD84
static int dialogDrawOptions(int win, int firstOption, int width, int height, int optionCount, ColorWithFlags color)
{
    STRUCT_56DAE0* dialog = &(_dialog[_tods]);
    STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[dialog->field_10]);

    unsigned char* data = nullptr;
    int dataWidth;
    int dataHeight;
    if (off_56DB74 != nullptr) {
        data = datafileRead(off_56DB74, &dataWidth, &dataHeight);
    }

    if (data != nullptr) {
        _fillBuf3x3(data, dataWidth, dataHeight, windowGetBuffer(win), windowGetWidth(win), windowGetHeight(win));
        internal_free_safe(data, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 1072
    } else if (_optionRGBset) {
        windowFill(win, 0, 0, width, height, dialogGetColor(gDialogOptionColorR, gDialogOptionColorG, gDialogOptionColorB));
    } else {
        windowFill(win, 0, 0, width, height, COLOR_DARK_GREY);
        windowDrawBorder(win);
    }

    if (_optionsWinDrawCallback != nullptr) {
        _optionsWinDrawCallback(win);
    }

    int oldFont = windowGetFont();
    int drawn = 0;
    int y = gDialogBorderY;
    for (int index = firstOption; index < optionCount; index++) {
        STRUCT_56DAE0_FIELD_4_FIELD_C* option = &(reply->field_C[index]);
        windowSetFont(option->field_18);

        int lines;
        char** strings = windowWordWrap(option->field_0, width - 2 * gDialogBorderX, 0, &lines);
        int optionHeight = fontGetLineHeight() * lines;
        if (y + optionHeight <= height - gDialogBorderY) {
            _printLine(win,
                strings,
                lines,
                width - 2 * gDialogBorderX,
                height - 2 * gDialogBorderY,
                gDialogBorderX,
                y,
                color,
                dialogGetTextAlignment(option->field_1A));
            drawn++;
        }
        windowFreeWordList(strings, lines);

        option->field_C = y;
        option->field_10 = optionHeight;
        y += optionHeight + gDialogOptionSpacing;
    }

    windowSetFont(oldFont);

    return drawn;
}

// 0x430074
static void dialogShowReply(int replyIndex)
{
    _replyWin = -1;
    _replyPlaying = 0;

    STRUCT_56DAE0_FIELD_4* reply = &(_dialog[_tods].field_4[replyIndex]);
    _replyWin = dialogCreateReplyWindow(static_cast<char*>(reply->field_0), static_cast<char*>(reply->field_8), 50, false, reply->field_1A);
    if (_replyWin != -1) {
        windowShow(_replyWin);
        windowRefresh(_replyWin);
    }
    mouseManagerResetMouse();
    mouseManagerShowMouse();
}

static void dialogDrawOption(int win, STRUCT_56DAE0_FIELD_4_FIELD_C* option, int width, ColorWithFlags color)
{
    _drawStr(win,
        option->field_0,
        option->field_18,
        width - 2 * gDialogBorderX,
        option->field_10,
        gDialogBorderX,
        option->field_C,
        color,
        dialogGetTextAlignment(option->field_1A),
        1);
}

// CE: The reply on screen, looked up again after every wait: a procedure run
// meanwhile may have added replies or options (which moves them in memory) or
// ended the dialog. nullptr when it is no longer the reply that was shown. A
// dialog started on top of this one leaves it as it is.
static STRUCT_56DAE0_FIELD_4* dialogGetShownReply(int level, int replyIndex, int optionCount)
{
    if (_tods < level || replyIndex >= _dialog[level].field_8) {
        return nullptr;
    }

    STRUCT_56DAE0_FIELD_4* reply = &(_dialog[level].field_4[replyIndex]);
    return reply->field_14 == optionCount ? reply : nullptr;
}

// Shows the current reply. A reply with one option or none waits for a click
// on it; one with more lists them and waits until one is picked or the
// dialog is left (Escape). Returns the option picked, or -1.
//
// 0x430268
static int dialogShowReplyAndOptions(int firstOption)
{
    int level = _tods;
    STRUCT_56DAE0* dialog = &(_dialog[level]);
    int replyIndex = dialog->field_10;
    STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[replyIndex]);
    int optionCount = reply->field_14;

    _topDialogLine = optionCount != 0 ? firstOption : -1;

    dialogShowReply(replyIndex);

    if (optionCount <= 1) {
        do {
            dialogGetInput();
        } while (_exitDialog == 0 && !_abortReply(1) && _game_user_wants_to_quit == GAME_QUIT_REQUEST_NONE);

        while (dialogGetInput() != -1) {
        }

        _endReply();
        _exitDialog = 0;

        reply = dialogGetShownReply(level, replyIndex, optionCount);
        if (reply == nullptr || _game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            return -1;
        }

        if (optionCount != 0) {
            reply->field_10 = _topDialogLine;
        }

        return _topDialogLine;
    }

    int screenWidth = screenGetWidth();
    int screenHeight = screenGetHeight();

    int width = dword_56DB64 != 0 ? dword_56DB64 : screenWidth * 300 / 640;

    int oldFont = windowGetFont();
    int contentHeight = gDialogBorderY;
    for (int index = 0; index < optionCount; index++) {
        STRUCT_56DAE0_FIELD_4_FIELD_C* option = &(reply->field_C[index]);
        windowSetFont(option->field_18);
        if (!dialogWidthFitsText(width)) {
            windowSetFont(oldFont);
            _endReply();
            return -1;
        }
        contentHeight += fontGetLineHeight() * dialogCountLines(option->field_0, width - 2 * gDialogBorderX) + gDialogOptionSpacing;
    }
    windowSetFont(oldFont);
    contentHeight += gDialogBorderY - gDialogOptionSpacing;

    int height = dword_56DB68 != 0 ? dword_56DB68 : contentHeight;
    int x = dword_56DB6C != 0 ? dword_56DB6C : (screenWidth - width) / 2;
    int y = dword_56DB70 != 0 ? dword_56DB70 : screenHeight * 320 / 480;
    if (y + height > screenHeight) {
        y = screenHeight - height;
    }

    ColorWithFlags textColor = scriptWindowGetTextColor() | scriptWindowGetTextFlags();
    ColorWithFlags highlightColor = scriptWindowGetHighlightColor() | scriptWindowGetTextFlags();

    Color backgroundColor = _optionRGBset
        ? dialogGetColor(gDialogOptionColorR, gDialogOptionColorG, gDialogOptionColorB)
        : COLOR_DARK_GREY;
    int win = dialogCreateWindow(x, y, width, height, backgroundColor, off_56DB74);
    if (win == -1) {
        _endReply();
        return -1;
    }

    // A click anywhere in the window comes back as 0x100.
    buttonCreate(win, 0, 0, width, height, -1, -1, -1, 0x100);

    int drawn = dialogDrawOptions(win, _topDialogLine, width, height, optionCount, textColor);
    windowShow(win);
    windowRefresh(win);
    mouseManagerResetMouse();
    mouseManagerShowMouse();

    int picked = -1;
    int highlighted = -1;
    bool left = false;
    while (true) {
        int keyCode = dialogGetInput();
        if (_exitDialog != 0 || keyCode == KEY_ESCAPE || _game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE) {
            left = true;
            break;
        }

        reply = dialogGetShownReply(level, replyIndex, optionCount);
        if (reply == nullptr) {
            left = true;
            break;
        }

        // CE: The script waiting here may have quit or ended the game.
        if (gDialogWaitingProgram != nullptr && gDialogWaitingProgram->exited) {
            left = true;
            break;
        }

        int mouseX;
        int mouseY;
        mouseGetPosition(&mouseX, &mouseY);
        int windowAtMouse = windowGetAtPoint(mouseX, mouseY);

        if (windowAtMouse != win && highlighted != -1) {
            dialogDrawOption(win, &(reply->field_C[highlighted]), width, textColor);
            highlighted = -1;
        }

        mouseX -= x;
        mouseY -= y;

        int hovered = highlighted;
        if (windowAtMouse == win) {
            hovered = _topDialogLine;
            int bottom = gDialogBorderY;
            while (hovered < optionCount) {
                STRUCT_56DAE0_FIELD_4_FIELD_C* option = &(reply->field_C[hovered]);
                bottom += option->field_10;
                if (bottom > height - gDialogBorderY) {
                    hovered = optionCount;
                    break;
                }

                bottom += gDialogOptionSpacing;
                if (option->field_C <= mouseY && option->field_C + option->field_10 >= mouseY) {
                    break;
                }

                hovered++;
            }

            if (hovered == optionCount) {
                if (highlighted != -1) {
                    dialogDrawOption(win, &(reply->field_C[highlighted]), width, textColor);
                    highlighted = -1;
                }
                continue;
            }

            if (hovered != highlighted) {
                if (highlighted != -1) {
                    dialogDrawOption(win, &(reply->field_C[highlighted]), width, textColor);
                }
                highlighted = hovered;
                dialogDrawOption(win, &(reply->field_C[highlighted]), width, highlightColor);
            }
        }

        // 0x200 and 0x400 scroll the list one option up or down. Nothing in
        // the 1998 game sends them: the scroll buttons scripts describe
        // (sayScrollUp, sayScrollDown) are kept but never made.
        if (keyCode == 0x100) {
            picked = hovered;
        } else if (keyCode == 0x200) {
            _topDialogLine = std::max(_topDialogLine - 1, 0);
            drawn = dialogDrawOptions(win, _topDialogLine, width, height, optionCount, textColor);
            windowShow(win);
            windowRefresh(win);
            highlighted = -1;
        } else if (keyCode == 0x400) {
            if (_topDialogLine + 1 + drawn <= optionCount) {
                _topDialogLine = std::min(_topDialogLine + 1, optionCount);
                drawn = dialogDrawOptions(win, _topDialogLine, width, height, optionCount, textColor);
                windowShow(win);
                windowRefresh(win);
                highlighted = -1;
            }
        }

        if (picked != -1) {
            break;
        }
    }

    if (!left) {
        while (_exitDialog == 0 && dialogGetInput() != -1) {
        }
    }

    _endReply();
    windowDestroy(win);
    _exitDialog = 0;

    reply = dialogGetShownReply(level, replyIndex, optionCount);
    if (reply != nullptr) {
        reply->field_10 = _topDialogLine;
    }

    while (dialogGetInput() != -1) {
    }

    return reply != nullptr ? picked : -1;
}

// 0x430A94
static int dialogShowCurrentReply()
{
    STRUCT_56DAE0* dialog = &(_dialog[_tods]);
    int replyIndex = dialog->field_10;
    if (replyIndex < 0 || replyIndex >= dialog->field_8) {
        return -1;
    }

    STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[replyIndex]);
    int oldFont = windowGetFont();
    windowSetFont(reply->field_18);
    int rc = dialogShowReplyAndOptions(reply->field_10);
    windowSetFont(oldFont);
    return rc;
}

// Carries out the option picked. Returns 0 to go on with the reply that is
// current now: the one an option names, or the one its procedure made
// current (a reply without a name, or sayGotoReply). Otherwise 1, which ends
// the dialog.
//
// 0x430B38
static int dialogPickOption(int optionIndex)
{
    STRUCT_56DAE0* dialog = &(_dialog[_tods]);
    STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[dialog->field_10]);
    STRUCT_56DAE0_FIELD_4_FIELD_C* option = &(reply->field_C[optionIndex]);

    if (option->kind == 1) {
        // CE: The script names the procedure by number; one it does not have
        // ends the dialog.
        if (option->proc < 0 || option->proc >= dialog->field_0->procedureCount()) {
            return 1;
        }

        int replyIndex = dialog->field_10;
        dialog->field_18++;
        programExecuteProcedure(dialog->field_0, option->proc);
        // The procedure may have started or ended a dialog of its own.
        dialog = &(_dialog[_tods]);
        dialog->field_18--;
        return replyIndex == dialog->field_10 ? 1 : 0;
    }

    if (option->kind == 2 && option->string != nullptr) {
        for (int index = 0; index < dialog->field_8; index++) {
            const char* name = dialog->field_4[index].field_4;
            if (name != nullptr && compat_stricmp(name, option->string) == 0) {
                dialog->field_10 = index;
                return 0;
            }
        }
    }

    return 1;
}

// 0x430CEC
static int dialogRun()
{
    _inDialog++;

    int rc = -1;
    while (_tods != -1) {
        rc = -1;
        int optionIndex = dialogShowCurrentReply();
        if (optionIndex == -1) {
            break;
        }

        rc = dialogPickOption(optionIndex);
        if (rc != 0) {
            break;
        }
    }

    _inDialog--;

    return rc;
}

// 0x431184 dialogGetExitPoint
int _dialogGetExitPoint()
{
    return _topDialogLine + (_topDialogReply << 16);
}

// 0x431198 dialogQuit
int _dialogQuit()
{
    if (_inDialog) {
        _exitDialog = 1;
    } else {
        _endDialog();
    }

    return 0;
}

// 0x4311B8 dialogSetOptionWindow
int dialogSetOptionWindow(int a1, int a2, int a3, int a4, char* a5)
{
    dword_56DB6C = a1;
    dword_56DB70 = a2;
    dword_56DB64 = a3;
    dword_56DB68 = a4;
    off_56DB74 = a5;
    return 0;
}

// 0x4311E0 dialogSetReplyWindow
int dialogSetReplyWindow(int a1, int a2, int a3, int a4, char* a5)
{
    dword_56DB84 = a1;
    dword_56DB88 = a2;
    dword_56DB7C = a3;
    dword_56DB80 = a4;
    off_56DB8C = a5;

    return 0;
}

// 0x431208 dialogSetBorder
int dialogSetBorder(int a1, int a2)
{
    gDialogBorderX = a1;
    gDialogBorderY = a2;

    return 0;
}

// 0x431218 dialogSetScrollUp
int _dialogSetScrollUp(int a1, int a2, char* a3, char* a4, char* a5, char* a6, int a7)
{
    _upButton = a1;
    dword_56DBD8 = a2;

    if (off_56DBE0 != nullptr) {
        internal_free_safe(off_56DBE0, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2750
    }
    off_56DBE0 = a3;

    if (off_56DBE4 != nullptr) {
        internal_free_safe(off_56DBE4, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2752
    }
    off_56DBE4 = a4;

    if (off_56DBE8 != nullptr) {
        internal_free_safe(off_56DBE8, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2754
    }
    off_56DBE8 = a5;

    if (off_56DBEC != nullptr) {
        internal_free_safe(off_56DBEC, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2756
    }
    off_56DBEC = a6;

    dword_56DBDC = a7;

    return 0;
}

// 0x4312C0 dialogSetScrollDown
int _dialogSetScrollDown(int a1, int a2, char* a3, char* a4, char* a5, char* a6, int a7)
{
    _downButton = a1;
    dword_56DBB8 = a2;

    if (off_56DBC0 != nullptr) {
        internal_free_safe(off_56DBC0, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2765
    }
    off_56DBC0 = a3;

    if (off_56DBC4 != nullptr) {
        internal_free_safe(off_56DBC4, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2767
    }
    off_56DBC4 = a4;

    if (off_56DBC8 != nullptr) {
        internal_free_safe(off_56DBC8, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2769
    }
    off_56DBC8 = a5;

    if (off_56DBCC != nullptr) {
        internal_free_safe(off_56DBCC, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2771
    }
    off_56DBCC = a6;

    dword_56DBBC = a7;

    return 0;
}

// 0x431368 dialogSetSpacing
int dialogSetOptionSpacing(int value)
{
    gDialogOptionSpacing = value;

    return 0;
}

// 0x431370 dialogSetOptionColor
int dialogSetOptionColor(float a1, float a2, float a3)
{
    gDialogOptionColorR = (int)(a1 * flt_501623);
    gDialogOptionColorG = (int)(a2 * flt_501623);
    gDialogOptionColorB = (int)(a3 * flt_501623);

    _optionRGBset = 1;

    return 0;
}

// 0x4313C8 dialogSetReplyColor
int dialogSetReplyColor(float a1, float a2, float a3)
{
    gDialogReplyColorR = (int)(a1 * flt_501627);
    gDialogReplyColorG = (int)(a2 * flt_501627);
    gDialogReplyColorB = (int)(a3 * flt_501627);

    _replyRGBset = 1;

    return 0;
}

// 0x431420 dialogSetOptionFlags
int _dialogSetOptionFlags(int flags)
{
    word_56DB60 = flags & 0xFFFF;

    return 1;
}

// 0x431430
void dialogInit()
{
}

// 0x431434 dialogClose
void _dialogClose()
{
    if (off_56DBE0) {
        internal_free_safe(off_56DBE0, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2818
    }

    if (off_56DBE4) {
        internal_free_safe(off_56DBE4, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2819
    }

    if (off_56DBE8) {
        internal_free_safe(off_56DBE8, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2820
    }

    if (off_56DBEC) {
        internal_free_safe(off_56DBEC, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2821
    }

    if (off_56DBC0) {
        internal_free_safe(off_56DBC0, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2823
    }

    if (off_56DBC4) {
        internal_free_safe(off_56DBC4, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2824
    }

    if (off_56DBC8) {
        internal_free_safe(off_56DBC8, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2825
    }

    if (off_56DBCC) {
        internal_free_safe(off_56DBCC, __FILE__, __LINE__); // "..\\int\\DIALOG.C", 2826
    }
}

// 0x431518 dialogGetDialogDepth
int _dialogGetDialogDepth()
{
    return _tods;
}

// 0x431520 dialogRegisterWinDrawCallbacks
void _dialogRegisterWinDrawCallbacks(DialogFunc1* a1, DialogFunc2* a2)
{
    _replyWinDrawCallback = a1;
    _optionsWinDrawCallback = a2;
}

// 0x431530 dialogToggleMediaFlag
int _dialogToggleMediaFlag(int a1)
{
    if ((a1 & _mediaFlag) == a1) {
        _mediaFlag &= ~a1;
    } else {
        _mediaFlag |= a1;
    }

    return _mediaFlag;
}

// 0x431554 dialogGetMediaFlag
int _dialogGetMediaFlag()
{
    return _mediaFlag;
}

} // namespace fallout
