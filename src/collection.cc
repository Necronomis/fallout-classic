#include "collection.h"

#include <atomic>
#include <chrono>
#include <stdlib.h>
#include <cstdarg>
#include <deque>
#include <errno.h>
#include <memory>
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <direct.h>
#include <io.h>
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
#if __ANDROID__
#include <jni.h>
#endif
#include <lodepng.h>

#include "color.h"
#include "config.h"
#include "debug.h"
#include "palette.h"
#include "platform_compat.h"
#include "svga.h"
#include "window_manager.h"

namespace fallout {

namespace {

constexpr char kPrefix[] = "@@FC ";
constexpr char kTitleId[] = "title";
// Loading a chapter took minutes on a machine whose renderer ran at 1 FPS.
constexpr int kReadyTimeoutMs = 180000;

bool gHost = false;
bool gInProcess = false;
std::string gNextChapter;
bool gHandoff = false;
bool gTitle = false;
std::string gChapterId;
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

// A write to an engine or a host that has just died must come back as an
// error; the default action of SIGPIPE ends the writer.
void ignoreBrokenPipe()
{
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
}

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

#if __ANDROID__
// Android has no host: the app restarts itself into the next chapter
// (MainActivity.switchChapter), which ends this process.
void androidSwitchChapter(const std::string& id)
{
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (env == nullptr || activity == nullptr) {
        debugPrint("Collection: no activity to switch to %s with\n", id.c_str());
        return;
    }

    // An exception left pending by an earlier call would make every call
    // below fail.
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID method = env->GetMethodID(activityClass, "switchChapter", "(Ljava/lang/String;)V");
    if (method != nullptr) {
        jstring target = env->NewStringUTF(id.c_str());
        env->CallVoidMethod(activity, method, target);
        env->DeleteLocalRef(target);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    debugPrint("Collection: the switch to %s did not happen\n", id.c_str());
    env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
}
#endif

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

#ifndef _WIN32
void closeOnExec(int fd)
{
    fcntl(fd, F_SETFD, fcntl(fd, F_GETFD) | FD_CLOEXEC);
}
#endif

struct Child {
#ifdef _WIN32
    HANDLE process = nullptr;
    HANDLE input = nullptr;
    HANDLE output = nullptr;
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

    // Waits for the reader to reach the end of the pipe. Only for a child that
    // has exited.
    void finishReading()
    {
        if (reader.joinable()) reader.join();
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
        if (process != nullptr) TerminateProcess(process, 1);
#else
        if (pid > 0) ::kill(pid, SIGKILL);
#endif
        waitExit(5000);
    }
};

// Starts an engine process with pipes on stdin/stdout. Returns nullptr on failure.
std::unique_ptr<Child> spawnChild(const std::string& id, const std::string& exe, const std::string& cwd, const std::vector<std::string>& args)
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
    SECURITY_ATTRIBUTES attributes = { sizeof(attributes), nullptr, TRUE };
    if (!CreatePipe(&childInput, &child->input, &attributes, 0)) return nullptr;
    SetHandleInformation(child->input, HANDLE_FLAG_INHERIT, 0);
    if (!CreatePipe(&child->output, &childOutput, &attributes, 0)) {
        CloseHandle(childInput);
        return nullptr;
    }
    SetHandleInformation(child->output, HANDLE_FLAG_INHERIT, 0);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = childInput;
    startup.hStdOutput = childOutput;
    startup.hStdError = childOutput;

    PROCESS_INFORMATION info;
    memset(&info, 0, sizeof(info));
    std::vector<char> commandLine(command.begin(), command.end());
    commandLine.push_back('\0');
    BOOL ok = CreateProcessA(exe.c_str(), commandLine.data(), nullptr, nullptr, TRUE, 0, nullptr, cwd.c_str(), &startup, &info);
    CloseHandle(childInput);
    CloseHandle(childOutput);
    if (!ok) {
        hostLog("spawn %s failed: %lu (%s)", id.c_str(), GetLastError(), exe.c_str());
        return nullptr;
    }
    CloseHandle(info.hThread);
    child->process = info.hProcess;
#else
    int inPipe[2] = { -1, -1 };
    int outPipe[2] = { -1, -1 };
    if (pipe(inPipe) != 0) return nullptr;
    if (pipe(outPipe) != 0) {
        close(inPipe[0]);
        close(inPipe[1]);
        return nullptr;
    }
    // The host's ends stay out of every engine started after this one: a
    // chapter holding the write end of another's stdin would keep that one
    // from seeing the host go away.
    closeOnExec(inPipe[1]);
    closeOnExec(outPipe[0]);

    pid_t pid = fork();
    if (pid < 0) {
        close(inPipe[0]);
        close(inPipe[1]);
        close(outPipe[0]);
        close(outPipe[1]);
        return nullptr;
    }
    if (pid == 0) {
        dup2(inPipe[0], STDIN_FILENO);
        dup2(outPipe[1], STDOUT_FILENO);
        close(inPipe[0]);
        close(inPipe[1]);
        close(outPipe[0]);
        close(outPipe[1]);
        if (chdir(cwd.c_str()) != 0) _exit(126);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
        execv(exe.c_str(), argv.data());
        _exit(127);
    }
    close(inPipe[0]);
    close(outPipe[1]);
    child->input = inPipe[1];
    child->output = outPipe[0];
    child->pid = pid;
#endif
    child->startReader();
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
        if (chapter == nullptr) return nullptr;
        dir = joinPath(gRoot, chapter->dir);
    }
    return spawnChild(id, joinPath(dir, gEngineExe), dir, args);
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

// Reads the chapter list and the folder layout from collection.ini.
bool loadCollection(const char* iniPath)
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
                gChapters.push_back(chapter);
            }
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
    }

    configFree(&config);
    return true;
}

// Starts an engine and waits until it has loaded. An engine that does not get
// that far is ended here: one left running would keep its pipe open, and the
// host would wait on it for good.
std::unique_ptr<Child> startEngine(const std::string& id)
{
    std::unique_ptr<Child> child = spawnEngine(id);
    if (child != nullptr && !waitReady(*child, kReadyTimeoutMs)) {
        child->kill();
        child = nullptr;
    }
    if (child == nullptr) hostLog("could not start %s", id.c_str());
    return child;
}

} // namespace

void collectionParseCommandLine(int argc, char** argv)
{
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--in-process") == 0 && i + 1 < argc) {
            gInProcess = true;
            gHandoff = true;
            gIniPath = argv[++i];
            gNextChapter = kTitleId;
        } else if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) {
            gHost = true;
            gIniPath = argv[++i];
        } else if (strcmp(argv[i], "--collection") == 0 && i + 1 < argc) {
            gIniPath = argv[++i];
        } else if (strcmp(argv[i], "--handoff") == 0) {
            gHandoff = true;
        } else if (strcmp(argv[i], "--title") == 0) {
            gTitle = true;
        } else if (strcmp(argv[i], "--chapter") == 0 && i + 1 < argc) {
            gChapterId = argv[++i];
        }
    }

    // Double-clicked (or started by Steam) with collection.ini next to the exe.
    if (!gHost && !gHandoff && argc >= 1) {
        std::string candidate = joinPath(directoryOf(argv[0]), "collection.ini");
        FILE* stream = fopen(candidate.c_str(), "rb");
        if (stream != nullptr) {
            fclose(stream);
            gInProcess = true;
            gHandoff = true;
            gNextChapter = kTitleId;
            gIniPath = candidate;
        }
    }

    if (!gIniPath.empty()) {
        // Children change directory, so everything is absolute from here on.
        gIniPath = absolutePath(gIniPath);
        if (!loadCollection(gIniPath.c_str()) && gInProcess) {
            fprintf(stderr, "Cannot load collection manifest %s\n", gIniPath.c_str());
            gNextChapter.clear();
        }
    }
}

bool collectionIsHost() { return gHost; }
bool collectionIsInProcess() { return gInProcess; }

bool collectionEnterNextChapter(std::string& executable)
{
    if (gNextChapter.empty()) {
        return false;
    }

    gTitle = gNextChapter == kTitleId;
    gChapterId.swap(gNextChapter);
    gNextChapter.clear();
    std::string dir = collectionOwnDir();
#ifdef _WIN32
    int result = _chdir(dir.c_str());
#else
    int result = chdir(dir.c_str());
#endif
    if (result != 0) {
        fprintf(stderr, "Cannot enter chapter directory %s: %s\n", dir.c_str(), strerror(errno));
        return false;
    }

    // Config readers use argv[0] to locate files alongside the chapter.
    executable = joinPath(dir, gEngineExe);
    return true;
}

bool collectionIsHandoff() { return gHandoff; }
bool collectionIsTitle() { return gTitle; }
bool collectionHostGone() { return gHandoff && gHostGone; }
const std::vector<CollectionChapter>& collectionChapters() { return gChapters; }

std::string collectionOwnDir()
{
    if (gIniPath.empty()) return std::string();
    if (gTitle) return joinPath(gRoot, gTitleDir);
    const CollectionChapter* chapter = findChapter(gChapterId);
    return chapter != nullptr ? joinPath(gRoot, chapter->dir) : std::string();
}

std::string collectionClassicInterfaceDir()
{
    if (gChapterId != "olympus") return {};
    const CollectionChapter* donor = findChapter("fallout2");
    return donor != nullptr ? joinPath(gRoot, donor->dir) : std::string();
}

void collectionStartIo()
{
#if !__ANDROID__
    if (!gHandoff || gInProcess) return;
    ignoreBrokenPipe();
    std::thread(readCommands).detach();
#endif
}

void collectionWaitForShow()
{
    if (!gHandoff || gSdlWindow == nullptr) return;

    if (gInProcess) {
        SDL_ShowWindow(gSdlWindow);
        renderPresent();
        return;
    }

#if __ANDROID__
    // Nothing to wait for: the previous chapter's process is already gone.
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    SDL_ShowWindow(gSdlWindow);
    renderPresent();
#else

    // If the host dies, a chapter carries on by itself; a title could not
    // start anything, so it goes too.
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
    // The first title, and the one that follows a chapter that died, have
    // nobody to hand them the foreground, so take it the forceful way.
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
#endif
}

bool collectionSwitchTo(const std::string& id)
{
    if (!gHandoff || gHostGone) return false;

    if (gInProcess) {
        const CollectionChapter* chapter = findChapter(id);
        if (id != kTitleId && chapter == nullptr) {
            return false;
        }
        std::string dir = joinPath(gRoot, chapter != nullptr ? chapter->dir : gTitleDir);
        if (!compat_is_dir(dir.c_str())) {
            return false;
        }
        gNextChapter = id;
        return true;
    }

    gFailRequested = false;
    int card = showLoadingCard(id);

#if __ANDROID__
    androidSwitchChapter(id);
    // The restart ends this process; still here after a few seconds, it did
    // not happen.
    for (int waited = 0; waited < 5000; waited += 16) {
        SDL_PumpEvents();
        renderPresent();
        SDL_Delay(16);
    }
#else
#ifdef _WIN32
    // Let the next chapter's window take the foreground from us.
    AllowSetForegroundWindow(ASFW_ANY);
#endif
    sendLine("SWITCH " + id);

    while (!gExitRequested && !gFailRequested && !gHostGone) {
        SDL_PumpEvents();
        renderPresent();
        SDL_Delay(16);
    }

    if (gExitRequested) {
        leaveNow();
    }
#endif

    // The host could not start it: back to where we were.
    paletteFadeTo(gPaletteBlack);
    if (card != -1) windowDestroy(card);
    return false;
}

void collectionQuit()
{
#if !__ANDROID__
    if (!gHandoff || gInProcess) return;
    sendLine("QUIT");
#endif
}

// "Fallout Classic.ini" holds one line, last=<id>.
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
    ignoreBrokenPipe();

    std::string logPath = joinPath(gRoot, "fallout-classic.log");
    gHostLog = fopen(logPath.c_str(), "w");
    if (gHostLog != nullptr) {
        // Engines are started with handle inheritance; the log is not theirs.
#ifdef _WIN32
        SetHandleInformation(reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(gHostLog))), HANDLE_FLAG_INHERIT, 0);
#else
        closeOnExec(fileno(gHostLog));
#endif
    }
    hostLog("host: %s, %zu chapters, title dir %s", gIniPath.c_str(), gChapters.size(), gTitleDir.c_str());

    std::unique_ptr<Child> current = startEngine(kTitleId);
    if (current == nullptr) return 1;
    current->send("SHOW");

    while (true) {
        std::string line;
        bool gotLine = current->popLine(line);
        if (!gotLine && !current->alive()) {
            // Its last line (QUIT from a closed window) may still be on its
            // way through the reader.
            current->finishReading();
            gotLine = current->popLine(line);
            if (!gotLine) {
                // Closed or crashed without asking: from the title that ends the
                // session, from a chapter it falls back to the title.
                hostLog("%s exited without a request", current->id.c_str());
                if (current->id == kTitleId) break;
                current = startEngine(kTitleId);
                if (current == nullptr) break;
                current->send("SHOW");
                continue;
            }
        }
        if (!gotLine) {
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
        std::unique_ptr<Child> next = startEngine(target);
        if (next == nullptr) {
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

    hostLog("host done");
    if (gHostLog != nullptr) fclose(gHostLog);
    return 0;
}

} // namespace fallout
