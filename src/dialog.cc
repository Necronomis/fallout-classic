#include "dialog.h"

#include <string.h>

#include <vector>

#include "color.h"
#include "draw.h"
#include "game.h"
#include "geometry.h"
#include "input.h"
#include "memory_manager.h"
#include "mouse.h"
#include "movie.h"
#include "platform_compat.h"
#include "svga.h"
#include "text_font.h"
#include "window.h"
#include "window_manager.h"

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
static void dialogDrawReply(int windowIndex, STRUCT_56DAE0_FIELD_4* reply);
static int dialogPickOption(int windowIndex, STRUCT_56DAE0_FIELD_4* reply);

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

// Adds a reply to the dialog being built and makes it the one options are
// added to. The reply keeps the title, font and flags set at this moment.
static void _replyAddNew(const char* name, const char* text)
{
    STRUCT_56DAE0* dialog = &(_dialog[_tods]);

    if (dialog->field_4 == nullptr) {
        dialog->field_8 = 1;
        dialog->field_4 = (STRUCT_56DAE0_FIELD_4*)internal_malloc_safe(sizeof(STRUCT_56DAE0_FIELD_4), __FILE__, __LINE__);
    } else {
        dialog->field_8++;
        dialog->field_4 = (STRUCT_56DAE0_FIELD_4*)internal_realloc_safe(dialog->field_4, sizeof(STRUCT_56DAE0_FIELD_4) * dialog->field_8, __FILE__, __LINE__);
    }

    STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[dialog->field_8 - 1]);
    reply->field_0 = dialogCopyString(gDialogReplyTitle);
    reply->field_4 = dialogCopyString(name);
    reply->field_8 = dialogCopyString(text);
    reply->field_C = nullptr;
    reply->field_10 = word_56DB60;
    reply->field_14 = 0;
    reply->field_18 = windowGetFont();

    dialog->field_C = dialog->field_8 - 1;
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
    if (_dialog[_tods].field_C == -1) {
        return 0;
    }

    _replyAddOption(a1, a2, 0);

    return 0;
}

// 0x430F38 dialogOptionProc
int _dialogOptionProc(const char* a1, int a2)
{
    if (_dialog[_tods].field_C == -1) {
        return 1;
    }

    _replyAddOptionProc(a1, a2, 0);

    return 0;
}

// 0x430FD4 dialogMessage
int dialogMessage(const char* a1, const char* a2, int timeout)
{
    // TODO: Incomplete.
    return -1;
}

// Shows the replies of the dialog on top of the stack, one at a time, each
// with its options, until an option is picked whose procedure adds no reply,
// or the script quits the dialog. An option that names a reply shows that
// reply.
//
// CE: The original of this function and of the ones it drew its two windows
// with is not reconstructed. This is written from what scripts are promised:
// the reply and option windows, border, spacing, colors, fonts and flags
// they set, and the way procedures of the script run while it waits here.
// The scroll buttons, the reply title and replies with media are left out.
//
// 0x431088 dialogGo
int dialogGo(int a1)
{
    if (_tods == -1) {
        return -1;
    }

    if (_inDialog != 0) {
        return -2;
    }

    STRUCT_56DAE0* dialog = &(_dialog[_tods]);
    Program* program = dialog->field_0;

    int replyIndex = dialog->field_10 != -1 ? dialog->field_10 : (a1 >> 16);

    // The script waits in its sayend. Procedures called into it meanwhile -
    // hooks, button procedures, the option picked - have to run now, which
    // the flag set around the wait would put off.
    int childCallFlag = program->flags & PROGRAM_FLAG_CHILD_CALL;
    program->flags &= ~PROGRAM_FLAG_CHILD_CALL;
    gDialogWaitingProgram = program;
    gDialogWaitingInstructionPointer = program->instructionPointer;

    _inDialog = 1;
    _exitDialog = 0;

    int replyWindowIndex = -1;
    int optionsWindowIndex = -1;
    if (dword_56DB7C > 0 && dword_56DB80 > 0) {
        replyWindowIndex = scriptWindowCreate("dialogReply", dword_56DB84, dword_56DB88, dword_56DB7C, dword_56DB80, COLOR_BLACK | DRAW_TEXT_FLAG_NONE, WINDOW_NONE);
    }
    if (dword_56DB64 > 0 && dword_56DB68 > 0) {
        optionsWindowIndex = scriptWindowCreate("dialogOptions", dword_56DB6C, dword_56DB70, dword_56DB64, dword_56DB68, COLOR_BLACK | DRAW_TEXT_FLAG_NONE, WINDOW_NONE);
    }

    while (_exitDialog == 0 && replyIndex >= 0 && replyIndex < dialog->field_8) {
        dialog->field_10 = replyIndex;

        STRUCT_56DAE0_FIELD_4* reply = &(dialog->field_4[replyIndex]);

        if (replyWindowIndex != -1) {
            dialogDrawReply(replyWindowIndex, reply);
        }

        int optionIndex = -1;
        if (optionsWindowIndex != -1) {
            optionIndex = dialogPickOption(optionsWindowIndex, reply);
        }

        if (optionIndex == -1) {
            break;
        }

        // The procedure can add replies, which moves them.
        STRUCT_56DAE0_FIELD_4_FIELD_C option = dialog->field_4[replyIndex].field_C[optionIndex];
        if (option.kind == 2) {
            replyIndex = -1;
            if (option.string != nullptr) {
                for (int index = 0; index < dialog->field_8; index++) {
                    const char* name = dialog->field_4[index].field_4;
                    if (name != nullptr && compat_stricmp(name, option.string) == 0) {
                        replyIndex = index;
                        break;
                    }
                }
            }
        } else {
            // A procedure that adds a reply goes on with the dialog: that
            // reply is shown next (Olympus's crafting screen moves from page
            // to page this way). One that adds none ends it.
            int replyCount = dialog->field_8;
            programExecuteProcedure(program, option.proc);
            if (dialog->field_8 <= replyCount) {
                break;
            }
            replyIndex = replyCount;
        }
    }

    if (replyWindowIndex != -1) {
        scriptWindowDelete("dialogReply");
    }
    if (optionsWindowIndex != -1) {
        scriptWindowDelete("dialogOptions");
    }

    _endDialog();

    _inDialog = 0;
    _exitDialog = 0;
    gDialogWaitingProgram = nullptr;
    program->flags |= childCallFlag;

    return 0;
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

static TextAlignment dialogGetTextAlignment(int flags)
{
    TextAlignment textAlignment = static_cast<TextAlignment>(flags & 0x03);
    return textAlignmentIsValid(textAlignment) ? textAlignment : TEXT_ALIGNMENT_LEFT;
}

// Paints the background of a dialog window and returns the window itself.
static int dialogPrepareWindow(int windowIndex, const char* windowName, char* backgroundFileName)
{
    int win = scriptWindowGetWindow(windowIndex);
    if (win == -1) {
        return -1;
    }

    if (scriptWindowPush(windowName) != -1) {
        if (backgroundFileName != nullptr) {
            scriptWindowDisplay(backgroundFileName, 0, 0, windowGetWidth(win), windowGetHeight(win));
        } else {
            bufferFill(windowGetBuffer(win), windowGetWidth(win), windowGetHeight(win), windowGetWidth(win), _colorTable[0]);
        }
        _popWindow();
    }

    return win;
}

static void dialogDrawReply(int windowIndex, STRUCT_56DAE0_FIELD_4* reply)
{
    int win = dialogPrepareWindow(windowIndex, "dialogReply", off_56DB8C);
    if (win == -1) {
        return;
    }

    if (reply->field_8 != nullptr) {
        Color color = _replyRGBset
            ? _colorTable[gDialogReplyColorB | (gDialogReplyColorG << 5) | (gDialogReplyColorR << 10)]
            : scriptWindowGetTextColor();

        _drawStr(win,
            static_cast<char*>(reply->field_8),
            reply->field_18,
            windowGetWidth(win) - 2 * gDialogBorderX,
            windowGetHeight(win) - 2 * gDialogBorderY,
            gDialogBorderX,
            gDialogBorderY,
            color | scriptWindowGetTextFlags(),
            dialogGetTextAlignment(reply->field_10),
            0);
    }

    windowRefresh(win);
}

static void dialogDrawOption(int win, STRUCT_56DAE0_FIELD_4_FIELD_C* option, const Rect* rect, bool highlighted)
{
    if (option->field_0 == nullptr) {
        return;
    }

    Color color;
    if (highlighted) {
        color = scriptWindowGetHighlightColor();
    } else if (_optionRGBset) {
        color = _colorTable[gDialogOptionColorB | (gDialogOptionColorG << 5) | (gDialogOptionColorR << 10)];
    } else {
        color = scriptWindowGetTextColor();
    }

    _drawStr(win,
        option->field_0,
        option->field_18,
        rect->right - rect->left,
        rect->bottom - rect->top,
        rect->left,
        rect->top,
        color | scriptWindowGetTextFlags(),
        dialogGetTextAlignment(option->field_1A),
        0);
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

// Lists the options of |reply| and waits until one is picked. Returns its
// index, or -1 when the dialog is quit.
static int dialogPickOption(int windowIndex, STRUCT_56DAE0_FIELD_4* reply)
{
    int win = dialogPrepareWindow(windowIndex, "dialogOptions", off_56DB74);
    if (win == -1) {
        return -1;
    }

    int oldFont = windowGetFont();

    // Options are stacked from the top border down, as many as fit.
    std::vector<Rect> rects;
    int width = windowGetWidth(win) - 2 * gDialogBorderX;
    int maxY = windowGetHeight(win) - gDialogBorderY;
    int y = gDialogBorderY;
    for (int index = 0; index < reply->field_14; index++) {
        STRUCT_56DAE0_FIELD_4_FIELD_C* option = &(reply->field_C[index]);
        if (option->field_0 == nullptr) {
            break;
        }

        windowSetFont(option->field_18);

        int lines;
        char** strings = windowWordWrap(option->field_0, width, 0, &lines);
        windowFreeWordList(strings, lines);

        int height = lines * fontGetLineHeight();
        if (y + height > maxY) {
            break;
        }

        Rect rect;
        rect.left = gDialogBorderX;
        rect.top = y;
        rect.right = gDialogBorderX + width;
        rect.bottom = y + height;
        rects.push_back(rect);

        dialogDrawOption(win, option, &rect, false);

        y += height + gDialogOptionSpacing;
    }

    windowSetFont(oldFont);
    windowRefresh(win);

    Program* program = _dialog[_tods].field_0;
    int highlightedIndex = -1;
    int pickedIndex = -1;

    while (_exitDialog == 0 && pickedIndex == -1) {
        sharedFpsLimiter.mark();

        inputGetInput();
        dialogRunQueuedProcedures(program);

        if (_game_user_wants_to_quit != GAME_QUIT_REQUEST_NONE || program->exited) {
            break;
        }

        Rect windowRect;
        windowGetRect(win, &windowRect);

        int mouseX;
        int mouseY;
        mouseGetPosition(&mouseX, &mouseY);
        mouseX -= windowRect.left;
        mouseY -= windowRect.top;

        int hoveredIndex = -1;
        if (windowGetAtPoint(mouseX + windowRect.left, mouseY + windowRect.top) == win) {
            for (size_t index = 0; index < rects.size(); index++) {
                if (mouseX >= rects[index].left && mouseX < rects[index].right && mouseY >= rects[index].top && mouseY < rects[index].bottom) {
                    hoveredIndex = static_cast<int>(index);
                    break;
                }
            }
        }

        if (hoveredIndex != highlightedIndex) {
            if (highlightedIndex != -1) {
                dialogDrawOption(win, &(reply->field_C[highlightedIndex]), &(rects[highlightedIndex]), false);
            }
            if (hoveredIndex != -1) {
                dialogDrawOption(win, &(reply->field_C[hoveredIndex]), &(rects[hoveredIndex]), true);
            }
            highlightedIndex = hoveredIndex;
        }

        if (hoveredIndex != -1 && (mouseGetEvent() & MouseButtonEvent::LeftButtonUp) != MouseButtonEvent::None) {
            pickedIndex = hoveredIndex;
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    return _exitDialog == 0 ? pickedIndex : -1;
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
