#include "collection.h"

#include <atomic>
#include <chrono>
#include <climits>
#include <stdlib.h>
#include <cstdarg>
#include <deque>
#include <memory>
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <SDL.h>
#ifdef _WIN32
#include <SDL_syswm.h>
#endif
#include <lodepng.h>

#include "color.h"
#include "config.h"
#include "palette.h"
#include "svga.h"
#include "window_manager.h"

namespace fallout {

namespace {

constexpr char kPrefix[] = "@@FC ";
constexpr char kTitleId[] = "title";

bool gHost = false;
bool gHandoff = false;
bool gTitle = false;
std::string gIniPath;
std::string gRoot;
std::string gTitleDir = "Title";
std::string gEngineExe = "fallout2-ce.exe";
std::vector<CollectionChapter> gChapters;

std::atomic<bool> gShowRequested { false };
std::atomic<bool> gExitRequested { false };
std::atomic<bool> gFailRequested { false };
std::atomic<bool> gHostGone { false };

std::string nativePath(std::string path)
{
#ifndef _WIN32
    for (char& ch : path) {
        if (ch == '\\') ch = '/';
    }
#endif
    return path;
}

std::string joinPath(const std::string& a, const std::string& b)
{
    if (a.empty()) return nativePath(b);
#ifdef _WIN32
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    std::string out = a;
    if (out.back() != '\\' && out.back() != '/') out += sep;
    return nativePath(out + b);
}

std::string absolutePath(const std::string& path)
{
#ifdef _WIN32
    char buffer[MAX_PATH];
    DWORD length = GetFullPathNameA(path.c_str(), MAX_PATH, buffer, nullptr);
    return length > 0 && length < MAX_PATH ? std::string(buffer) : path;
#else
    char* resolved = realpath(path.c_str(), nullptr);
    if (resolved == nullptr) return path;
    std::string out = resolved;
    free(resolved);
    return out;
#endif
}

std::string directoryOf(const std::string& path)
{
    size_t pos = path.find_last_of("\\/");
    return pos == std::string::npos ? std::string(".") : path.substr(0, pos);
}

// ---------------------------------------------------------------------------
// Chapter side: talk to the host over stdin/stdout.

// Leaves at once. The next chapter's window is already on top, nothing is in
// progress, and skipping teardown means no shutdown path can pop a crash box.
[[noreturn]] void leaveNow()
{
#ifdef _WIN32
    TerminateProcess(GetCurrentProcess(), 0);
#endif
    _exit(0);
}

void sendLine(const std::string& message)
{
    std::string line = kPrefix + message + "\n";
#ifdef _WIN32
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out != nullptr && out != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(out, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        FlushFileBuffers(out);
    }
#else
    ssize_t ignored = write(STDOUT_FILENO, line.data(), line.size());
    (void)ignored;
#endif
}

void handleCommand(const std::string& line)
{
    if (line.rfind(kPrefix, 0) != 0) return;
    std::string command = line.substr(strlen(kPrefix));
    if (command == "SHOW") {
        gShowRequested = true;
    } else if (command == "EXIT") {
        gExitRequested = true;
    } else if (command == "FAIL") {
        gFailRequested = true;
    }
}

void readCommands()
{
    std::string pending;
    char buffer[256];
    while (true) {
#ifdef _WIN32
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        DWORD count = 0;
        if (in == nullptr || in == INVALID_HANDLE_VALUE || !ReadFile(in, buffer, sizeof(buffer), &count, nullptr) || count == 0) {
            break;
        }
#else
        ssize_t count = read(STDIN_FILENO, buffer, sizeof(buffer));
        if (count <= 0) {
            break;
        }
#endif
        pending.append(buffer, static_cast<size_t>(count));
        size_t newline;
        while ((newline = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, newline);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            pending.erase(0, newline + 1);
            handleCommand(line);
        }
    }
    gHostGone = true;
}

// Loading card: an indexed PNG in the collection's title folder, drawn over a
// black screen and faded in with its own palette.
int showLoadingCard(const std::string& id)
{
    std::string path = joinPath(joinPath(gRoot, gTitleDir), "data\\art\\fc\\card_" + id + ".png");
    std::vector<unsigned char> encoded;
    if (lodepng::load_file(encoded, path) != 0) return -1;

    lodepng::State state;
    state.decoder.color_convert = 0;
    std::vector<unsigned char> pixels;
    unsigned width = 0;
    unsigned height = 0;
    if (lodepng::decode(pixels, width, height, state, encoded) != 0) return -1;
    const LodePNGColorMode& color = state.info_png.color;
    if (color.colortype != LCT_PALETTE || color.bitdepth != 8) return -1;

    int screenWidth = screenGetWidth();
    int screenHeight = screenGetHeight();
    int win = windowCreate(0, 0, screenWidth, screenHeight, static_cast<ColorWithFlags>(0), WINDOW_MOVE_ON_TOP);
    if (win == -1) return -1;

    unsigned char* buffer = windowGetBuffer(win);
    int x0 = (screenWidth - static_cast<int>(width)) / 2;
    int y0 = (screenHeight - static_cast<int>(height)) / 2;
    for (int y = 0; y < static_cast<int>(height); y++) {
        int sy = y0 + y;
        if (sy < 0 || sy >= screenHeight) continue;
        for (int x = 0; x < static_cast<int>(width); x++) {
            int sx = x0 + x;
            if (sx < 0 || sx >= screenWidth) continue;
            buffer[sy * screenWidth + sx] = pixels[y * width + x];
        }
    }
    windowRefresh(win);

    // The game palette is 6 bits per channel.
    static unsigned char palette[256 * 3];
    memset(palette, 0, sizeof(palette));
    for (size_t index = 0; index < color.palettesize && index < 256; index++) {
        palette[index * 3] = color.palette[index * 4] >> 2;
        palette[index * 3 + 1] = color.palette[index * 4 + 1] >> 2;
        palette[index * 3 + 2] = color.palette[index * 4 + 2] >> 2;
    }
    paletteFadeTo(palette);
    return win;
}

// ---------------------------------------------------------------------------
// Host side: one engine process at a time, plus the next one while it loads.

FILE* gHostLog = nullptr;

void hostLog(const char* format, ...)
{
    if (gHostLog == nullptr) return;
#ifdef _WIN32
    SYSTEMTIME now;
    GetLocalTime(&now);
    fprintf(gHostLog, "%02d:%02d:%02d.%03d ", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
#else
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    struct tm local;
    localtime_r(&now.tv_sec, &local);
    fprintf(gHostLog, "%02d:%02d:%02d.%03ld ", local.tm_hour, local.tm_min, local.tm_sec, now.tv_nsec / 1000000);
#endif
    va_list args;
    va_start(args, format);
    vfprintf(gHostLog, format, args);
    va_end(args);
    fputc('\n', gHostLog);
    fflush(gHostLog);
}

struct Child {
#ifdef _WIN32
    HANDLE process = nullptr;
    HANDLE input = nullptr;
    HANDLE output = nullptr;
    // Classic chapters run in a job, so a launcher exe that starts the real
    // game and quits (Resurrection's fores.exe) still counts until the game ends.
    HANDLE job = nullptr;
#else
    pid_t pid = -1;
    int input = -1;
    int output = -1;
#endif
    std::string id;
    std::thread reader;
    std::mutex mutex;
    std::deque<std::string> lines;

    ~Child()
    {
        if (reader.joinable()) reader.join();
#ifdef _WIN32
        if (input != nullptr) CloseHandle(input);
        if (output != nullptr) CloseHandle(output);
        if (process != nullptr) CloseHandle(process);
        if (job != nullptr) CloseHandle(job);
#else
        if (input != -1) close(input);
        if (output != -1) close(output);
#endif
    }

    void startReader()
    {
        reader = std::thread([this]() {
            std::string pending;
            char buffer[4096];
            while (true) {
#ifdef _WIN32
                DWORD count = 0;
                if (!ReadFile(output, buffer, sizeof(buffer), &count, nullptr) || count == 0) break;
#else
                ssize_t count = read(output, buffer, sizeof(buffer));
                if (count <= 0) break;
#endif
                pending.append(buffer, static_cast<size_t>(count));
                size_t newline;
                while ((newline = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, newline);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    pending.erase(0, newline + 1);
                    if (line.rfind(kPrefix, 0) == 0) {
                        std::lock_guard<std::mutex> lock(mutex);
                        lines.push_back(line.substr(strlen(kPrefix)));
                    }
                }
            }
        });
    }

    bool popLine(std::string& line)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (lines.empty()) return false;
        line = lines.front();
        lines.pop_front();
        return true;
    }

    void send(const std::string& message)
    {
        std::string line = kPrefix + message + "\n";
#ifdef _WIN32
        if (input == nullptr) return;
        DWORD written = 0;
        WriteFile(input, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
#else
        if (input == -1) return;
        ssize_t ignored = write(input, line.data(), line.size());
        (void)ignored;
#endif
        hostLog("-> %s %s", id.c_str(), message.c_str());
    }

    bool alive()
    {
#ifdef _WIN32
        if (job != nullptr) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting;
            if (QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr)) {
                return accounting.ActiveProcesses > 0;
            }
        }
        return process != nullptr && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
#else
        if (pid <= 0) return false;
        int status = 0;
        pid_t rc = waitpid(pid, &status, WNOHANG);
        if (rc == pid) {
            pid = -1;
            return false;
        }
        return rc == 0;
#endif
    }

    bool waitExit(int timeoutMs)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (alive()) {
            if (std::chrono::steady_clock::now() > deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return true;
    }

    void kill()
    {
#ifdef _WIN32
        if (job != nullptr) TerminateJobObject(job, 1);
        if (process != nullptr) TerminateProcess(process, 1);
#else
        if (pid > 0) ::kill(pid, SIGKILL);
#endif
        waitExit(5000);
    }
};

// Starts an engine process with pipes on stdin/stdout. Returns nullptr on failure.
std::unique_ptr<Child> spawnChild(const std::string& id, const std::string& exe, const std::string& cwd, const std::vector<std::string>& args, bool pipes)
{
    auto child = std::make_unique<Child>();
    child->id = id;
#ifdef _WIN32
    std::string command = "\"" + exe + "\"";
    for (const std::string& arg : args) command += " \"" + arg + "\"";

    STARTUPINFOA startup;
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    HANDLE childInput = nullptr;
    HANDLE childOutput = nullptr;
    if (pipes) {
        SECURITY_ATTRIBUTES attributes = { sizeof(attributes), nullptr, TRUE };
        if (!CreatePipe(&childInput, &child->input, &attributes, 0)) return nullptr;
        SetHandleInformation(child->input, HANDLE_FLAG_INHERIT, 0);
        if (!CreatePipe(&child->output, &childOutput, &attributes, 0)) return nullptr;
        SetHandleInformation(child->output, HANDLE_FLAG_INHERIT, 0);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = childInput;
        startup.hStdOutput = childOutput;
        startup.hStdError = childOutput;
    }

    PROCESS_INFORMATION info;
    memset(&info, 0, sizeof(info));
    std::vector<char> commandLine(command.begin(), command.end());
    commandLine.push_back('\0');
    DWORD flags = pipes ? 0 : CREATE_SUSPENDED;
    BOOL ok = CreateProcessA(exe.c_str(), commandLine.data(), nullptr, nullptr, pipes ? TRUE : FALSE, flags, nullptr, cwd.c_str(), &startup, &info);
    if (childInput != nullptr) CloseHandle(childInput);
    if (childOutput != nullptr) CloseHandle(childOutput);
    if (!ok) {
        hostLog("spawn %s failed: %lu (%s)", id.c_str(), GetLastError(), exe.c_str());
        return nullptr;
    }
    if (!pipes) {
        // Everything the classic exe starts joins the job too.
        child->job = CreateJobObjectA(nullptr, nullptr);
        if (child->job != nullptr && !AssignProcessToJobObject(child->job, info.hProcess)) {
            hostLog("job for %s failed: %lu", id.c_str(), GetLastError());
            CloseHandle(child->job);
            child->job = nullptr;
        }
        ResumeThread(info.hThread);
    }
    CloseHandle(info.hThread);
    child->process = info.hProcess;
#else
    int inPipe[2] = { -1, -1 };
    int outPipe[2] = { -1, -1 };
    if (pipes && (pipe(inPipe) != 0 || pipe(outPipe) != 0)) return nullptr;

    pid_t pid = fork();
    if (pid < 0) return nullptr;
    if (pid == 0) {
        if (pipes) {
            dup2(inPipe[0], STDIN_FILENO);
            dup2(outPipe[1], STDOUT_FILENO);
            close(inPipe[0]);
            close(inPipe[1]);
            close(outPipe[0]);
            close(outPipe[1]);
        }
        if (chdir(cwd.c_str()) != 0) _exit(126);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
        execv(exe.c_str(), argv.data());
        _exit(127);
    }
    if (pipes) {
        close(inPipe[0]);
        close(outPipe[1]);
        child->input = inPipe[1];
        child->output = outPipe[0];
    }
    child->pid = pid;
#endif
    if (pipes) child->startReader();
    hostLog("spawned %s: %s (in %s)", id.c_str(), exe.c_str(), cwd.c_str());
    return child;
}

const CollectionChapter* findChapter(const std::string& id)
{
    for (const CollectionChapter& chapter : gChapters) {
        if (chapter.id == id) return &chapter;
    }
    return nullptr;
}

std::unique_ptr<Child> spawnEngine(const std::string& id)
{
    std::vector<std::string> args = { "--handoff", "--collection", gIniPath };
    std::string dir;
    if (id == kTitleId) {
        dir = joinPath(gRoot, gTitleDir);
        args.push_back("--title");
    } else {
        const CollectionChapter* chapter = findChapter(id);
        if (chapter == nullptr || chapter->classic) return nullptr;
        dir = joinPath(gRoot, chapter->dir);
    }
    return spawnChild(id, joinPath(dir, gEngineExe), dir, args, true);
}

// Waits for READY from a freshly started child. False if it died or timed out.
bool waitReady(Child& child, int timeoutMs)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    std::string line;
    while (std::chrono::steady_clock::now() < deadline) {
        while (child.popLine(line)) {
            hostLog("<- %s %s", child.id.c_str(), line.c_str());
            if (line == "READY") return true;
        }
        if (!child.alive()) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

#ifdef _WIN32
// A black, never-focused window. While a classic chapter is in front it sits
// directly behind the game's window: classic engines stop drawing a good half
// second before they close their window, and an undrawn window shows whatever
// is behind it. Once the game's window has gone it moves on top, until the
// title is back. If the player switches away from the game it gets out of
// the way.
enum class Cover {
    Hidden,
    Behind,
    OnTop,
};

HWND gCover = nullptr;
Cover gCoverState = Cover::Hidden;

void pumpMessages()
{
    MSG message;
    while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageA(&message);
    }
}

void setCover(Cover state, HWND game)
{
    if (state != Cover::Hidden && gCover == nullptr) {
        WNDCLASSA windowClass;
        memset(&windowClass, 0, sizeof(windowClass));
        windowClass.lpfnWndProc = DefWindowProcA;
        windowClass.hInstance = GetModuleHandleA(nullptr);
        windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        windowClass.lpszClassName = "FalloutClassicCover";
        RegisterClassA(&windowClass);
        gCover = CreateWindowExA(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            "FalloutClassicCover", "", WS_POPUP,
            0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
            nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
        gCoverState = Cover::Hidden;
    }
    if (gCover == nullptr) return;

    const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
    switch (state) {
    case Cover::Hidden:
        if (gCoverState != Cover::Hidden) ShowWindow(gCover, SW_HIDE);
        break;
    case Cover::Behind:
        // Re-placed whenever something has come between it and the game.
        if (gCoverState != Cover::Behind || GetWindow(game, GW_HWNDNEXT) != gCover) {
            if (gCoverState == Cover::OnTop) SetWindowPos(gCover, HWND_NOTOPMOST, 0, 0, 0, 0, flags);
            SetWindowPos(gCover, game, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
        }
        break;
    case Cover::OnTop:
        if (gCoverState != Cover::OnTop) SetWindowPos(gCover, HWND_TOPMOST, 0, 0, 0, 0, flags | SWP_SHOWWINDOW);
        break;
    }
    if (state != gCoverState) {
        static const char* const kNames[] = { "hidden", "behind the game", "on top" };
        hostLog("cover %s", kNames[static_cast<int>(state)]);
        gCoverState = state;
    }
    pumpMessages();
}

void destroyCover()
{
    if (gCover == nullptr) return;
    DestroyWindow(gCover);
    gCover = nullptr;
    gCoverState = Cover::Hidden;
    pumpMessages();
    hostLog("cover gone");
}

// Whether a window belongs to the chapter: its own process, or anything else
// in its job.
bool windowIsChapter(Child& child, HWND window)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == 0) return false;
    if (pid == GetProcessId(child.process)) return true;
    if (child.job == nullptr) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) return false;
    BOOL inJob = FALSE;
    IsProcessInJob(process, child.job, &inJob);
    CloseHandle(process);
    return inJob != FALSE;
}

struct WindowSearch {
    Child* child;
    HWND found;
};

BOOL CALLBACK findChapterWindowProc(HWND window, LPARAM param)
{
    WindowSearch* search = reinterpret_cast<WindowSearch*>(param);
    if (window != gCover && IsWindowVisible(window) && windowIsChapter(*search->child, window)) {
        search->found = window;
        return FALSE;
    }
    return TRUE;
}

// The chapter's front-most visible top-level window, or nullptr.
HWND findChapterWindow(Child& child)
{
    WindowSearch search = { &child, nullptr };
    EnumWindows(findChapterWindowProc, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

// One line describing the chapter's window, for the log when it changes.
std::string describeChapterWindow(HWND window)
{
    if (window == nullptr) return "none";
    RECT rect;
    GetWindowRect(window, &rect);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    char text[160];
    snprintf(text, sizeof(text), "pid %lu %s%s %ld,%ld %ldx%ld", pid,
        IsIconic(window) ? "minimized" : "shown",
        GetForegroundWindow() == window ? " foreground" : "",
        rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
    return text;
}
#else
void pumpMessages() { }
void destroyCover() { }
#endif

// Waits for a classic chapter's window to come up (or the game to quit), so
// the title's loading card can stay on screen until then. False if it never
// showed one.
bool waitForWindow(Child& child, int timeoutMs)
{
#ifdef _WIN32
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline && child.alive()) {
        if (findChapterWindow(child) != nullptr) {
            // Give it a moment to put its first frame up.
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            hostLog("%s window is up", child.id.c_str());
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    hostLog("%s showed no window", child.id.c_str());
    return false;
#else
    // No portable way to see another process's window: a short pause.
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs < 1000 ? timeoutMs : 1000);
    while (std::chrono::steady_clock::now() < until && child.alive()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
#endif
}

// Waits for a classic chapter to end, keeping the cover where it needs to be.
// A game whose window has been gone for a while but whose process lingers is
// left to finish on its own, so a hung exit cannot hold a black screen up.
void waitForClassic(Child& child, bool sawWindow)
{
#ifdef _WIN32
    std::string last;
    auto goneSince = std::chrono::steady_clock::time_point();
    while (child.alive()) {
        HWND game = findChapterWindow(child);
        std::string state = describeChapterWindow(game);
        if (state != last) {
            hostLog("%s window: %s", child.id.c_str(), state.c_str());
            last = state;
        }
        if (sawWindow) {
            HWND foreground = GetForegroundWindow();
            if (game == nullptr) {
                auto now = std::chrono::steady_clock::now();
                if (goneSince == std::chrono::steady_clock::time_point()) goneSince = now;
                if (now - goneSince > std::chrono::seconds(8)) {
                    hostLog("%s is still running with no window, not waiting for it", child.id.c_str());
                    return;
                }
                setCover(Cover::OnTop, nullptr);
            } else {
                goneSince = std::chrono::steady_clock::time_point();
                bool inFront = !IsIconic(game) && foreground != nullptr && (foreground == game || windowIsChapter(child, foreground));
                setCover(inFront ? Cover::Behind : Cover::Hidden, game);
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
#else
    (void)sawWindow;
    while (child.alive()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
#endif
}

} // namespace

// ---------------------------------------------------------------------------

void collectionParseCommandLine(int argc, char** argv)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) {
            gHost = true;
            gIniPath = argv[++i];
        } else if (strcmp(argv[i], "--collection") == 0 && i + 1 < argc) {
            gIniPath = argv[++i];
        } else if (strcmp(argv[i], "--handoff") == 0) {
            gHandoff = true;
        } else if (strcmp(argv[i], "--title") == 0) {
            gTitle = true;
        }
    }

    // Double-clicked (or started by Steam) with collection.ini next to the exe:
    // this is the host.
    if (!gHost && !gHandoff && argc >= 1) {
        std::string candidate = joinPath(directoryOf(argv[0]), "collection.ini");
        FILE* stream = fopen(candidate.c_str(), "rb");
        if (stream != nullptr) {
            fclose(stream);
            gHost = true;
            gIniPath = candidate;
        }
    }

    if (!gIniPath.empty()) {
        // Children change directory, so everything is absolute from here on.
        gIniPath = absolutePath(gIniPath);
        collectionLoad(gIniPath.c_str());
    }
}

bool collectionIsHost() { return gHost; }
bool collectionIsHandoff() { return gHandoff; }
bool collectionIsTitle() { return gTitle; }
bool collectionHostGone() { return gHandoff && gHostGone; }
const std::vector<CollectionChapter>& collectionChapters() { return gChapters; }
const std::string& collectionRoot() { return gRoot; }
std::string collectionPath(const std::string& relative) { return joinPath(gRoot, relative); }

bool collectionLoad(const char* iniPath)
{
    Config config;
    if (!configInit(&config)) return false;
    if (!configRead(&config, iniPath, false)) {
        configFree(&config);
        return false;
    }

    gRoot = directoryOf(iniPath);
    char* value = nullptr;
    if (configGetString(&config, "collection", "title_dir", &value)) gTitleDir = value;
    if (configGetString(&config, "collection", "engine_exe", &value)) gEngineExe = value;

    gChapters.clear();
    char* list = nullptr;
    if (configGetString(&config, "collection", "chapters", &list)) {
        std::string ids = list;
        size_t start = 0;
        while (start <= ids.size()) {
            size_t comma = ids.find(',', start);
            std::string id = ids.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            while (!id.empty() && id.front() == ' ') id.erase(0, 1);
            while (!id.empty() && id.back() == ' ') id.pop_back();
            if (!id.empty()) {
                CollectionChapter chapter;
                chapter.id = id;
                if (configGetString(&config, id.c_str(), "name", &value)) chapter.name = value;
                if (configGetString(&config, id.c_str(), "when", &value)) chapter.when = value;
                if (configGetString(&config, id.c_str(), "blurb", &value)) chapter.blurb = value;
                if (configGetString(&config, id.c_str(), "dir", &value)) chapter.dir = value;
                chapter.exe = gEngineExe;
                if (configGetString(&config, id.c_str(), "exe", &value)) chapter.exe = value;
                if (configGetString(&config, id.c_str(), "engine", &value)) chapter.classic = strcmp(value, "classic") == 0;
                if (configGetString(&config, id.c_str(), "classic_exe", &value)) chapter.classicExe = value;
                gChapters.push_back(chapter);
            }
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
    }

    configFree(&config);
    return true;
}

void collectionStartIo()
{
    if (!gHandoff) return;
    std::thread(readCommands).detach();
}

void collectionWaitForShow()
{
    if (!gHandoff || gSdlWindow == nullptr) return;

    // No time limit: a title loaded behind a classic chapter waits for as
    // long as that game runs. The host gives up on children that never get
    // this far. If the host dies, a chapter carries on by itself; a title
    // could not start anything, so it goes too.
    sendLine("READY");
    while (!gShowRequested && !gExitRequested && !gHostGone) {
        SDL_PumpEvents();
        SDL_Delay(10);
    }
    if (gExitRequested || (gHostGone && gTitle)) {
        leaveNow();
    }

    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_ShowWindow(gSdlWindow);
    // After a classic chapter nobody hands this process the foreground, so
    // take it the forceful way.
    SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "1");
    SDL_RaiseWindow(gSdlWindow);
    renderPresent();

#ifdef _WIN32
    // Keep asking for a moment if another program holds on to the
    // foreground, and tell the host how it went.
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    HWND window = SDL_GetWindowWMInfo(gSdlWindow, &info) ? info.info.win.window : nullptr;
    int attempts = 0;
    while (window != nullptr && GetForegroundWindow() != window && attempts < 20) {
        SDL_Delay(25);
        SDL_PumpEvents();
        SDL_RaiseWindow(gSdlWindow);
        attempts++;
    }
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    char note[96];
    snprintf(note, sizeof(note), "NOTE %s after %d retries (foreground pid %lu)",
        GetForegroundWindow() == window ? "in front" : "NOT in front", attempts, foregroundPid);
    sendLine(note);
#endif
}

bool collectionSwitchTo(const std::string& id, bool originalEngine)
{
    if (!gHandoff || gHostGone) return false;

    gFailRequested = false;
    int card = showLoadingCard(id);

#ifdef _WIN32
    // Let the next chapter's window take the foreground from us.
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    sendLine("SWITCH " + id + (originalEngine ? " classic" : ""));

    while (!gExitRequested && !gFailRequested && !gHostGone) {
        SDL_PumpEvents();
        renderPresent();
        SDL_Delay(16);
    }

    if (gExitRequested) {
        leaveNow();
    }

    // The host could not start it: back to where we were.
    paletteFadeTo(gPaletteBlack);
    if (card != -1) windowDestroy(card);
    return false;
}

void collectionQuit()
{
    if (!gHandoff) return;
    sendLine("QUIT");
}

// "Fallout Classic.ini" holds one line, last=<id>, as the old launcher wrote it.
std::string collectionLastChapter()
{
    FILE* stream = fopen(joinPath(gRoot, "Fallout Classic.ini").c_str(), "rb");
    if (stream == nullptr) return std::string();
    std::string last;
    char line[256];
    while (fgets(line, sizeof(line), stream) != nullptr) {
        std::string text = line;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
        if (text.rfind("last=", 0) == 0) last = text.substr(5);
    }
    fclose(stream);
    return last;
}

void collectionRememberChapter(const std::string& id)
{
    FILE* stream = fopen(joinPath(gRoot, "Fallout Classic.ini").c_str(), "wb");
    if (stream == nullptr) return;
    fprintf(stream, "last=%s\r\n", id.c_str());
    fclose(stream);
}

int collectionHostMain()
{
#ifdef _WIN32
    // The cover window is sized in real pixels.
    SetProcessDPIAware();
#endif

    std::string logPath = joinPath(gRoot, "fallout-classic.log");
    gHostLog = fopen(logPath.c_str(), "w");
    hostLog("host: %s, %zu chapters, title dir %s", gIniPath.c_str(), gChapters.size(), gTitleDir.c_str());

    std::unique_ptr<Child> current = spawnEngine(kTitleId);
    if (current == nullptr || !waitReady(*current, 180000)) {
        hostLog("title did not start");
        if (current != nullptr) current->kill();
        return 1;
    }
    current->send("SHOW");

    while (true) {
        std::string line;
        bool gotLine = current->popLine(line);
        if (!gotLine) {
            if (!current->alive()) {
                // Closed or crashed without asking: from the title that ends the
                // session, from a chapter it falls back to the title.
                hostLog("%s exited without a request", current->id.c_str());
                if (current->id == kTitleId) break;
                current = spawnEngine(kTitleId);
                if (current == nullptr || !waitReady(*current, 180000)) break;
                current->send("SHOW");
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        hostLog("<- %s %s", current->id.c_str(), line.c_str());
        if (line == "QUIT") {
            current->send("EXIT");
            if (!current->waitExit(15000)) current->kill();
            break;
        }

        if (line.rfind("SWITCH ", 0) != 0) continue;
        std::string target = line.substr(7);
        bool originalEngine = false;
        size_t space = target.find(' ');
        if (space != std::string::npos) {
            originalEngine = target.substr(space + 1) == "classic";
            target.erase(space);
        }
        const CollectionChapter* chapter = findChapter(target);

        std::string classicExe;
        if (chapter != nullptr && chapter->classic) {
            classicExe = chapter->exe;
        } else if (chapter != nullptr && originalEngine && !chapter->classicExe.empty()) {
            classicExe = chapter->classicExe;
        }

        if (!classicExe.empty()) {
            // A classic exe cannot take part in the handoff, so the title's
            // loading card stays up until the game's window does. The handoff
            // processes hold none of the single-instance locks the classic
            // exes check, so both can run at once.
            std::string dir = joinPath(gRoot, chapter->dir);
            std::unique_ptr<Child> classic = spawnChild(target, joinPath(dir, classicExe), dir, {}, false);
            if (classic == nullptr) {
                current->send("FAIL");
                continue;
            }
            bool sawWindow = waitForWindow(*classic, 60000);
            current->send("EXIT");
            if (!current->waitExit(15000)) current->kill();

            // Load the next title now, hidden, so it is on screen the moment
            // the game closes instead of after a desktop-coloured pause.
            current = spawnEngine(kTitleId);
            bool titleReady = current != nullptr && waitReady(*current, 180000);
            waitForClassic(*classic, sawWindow);
            hostLog("%s finished", target.c_str());
            if (!titleReady || !current->alive()) {
                hostLog("title was not ready, starting it again");
                if (current != nullptr) current->kill();
                current = spawnEngine(kTitleId);
                if (current == nullptr || !waitReady(*current, 180000)) break;
            }
            current->send("SHOW");
            // The title raises itself under the topmost cover; give it a
            // moment before taking the cover away.
            for (int index = 0; index < 20; index++) {
                pumpMessages();
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
            }
            destroyCover();
            continue;
        }

        std::unique_ptr<Child> next = spawnEngine(target);
        if (next == nullptr || !waitReady(*next, 180000)) {
            hostLog("could not start %s", target.c_str());
            if (next != nullptr) next->kill();
            current->send("FAIL");
            continue;
        }

        // Both windows are black now: show the new one on top, then let the
        // old one go.
        next->send("SHOW");
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        current->send("EXIT");
        if (!current->waitExit(15000)) current->kill();
        current = std::move(next);
    }

    destroyCover();
    hostLog("host done");
    if (gHostLog != nullptr) fclose(gHostLog);
    return 0;
}

} // namespace fallout
