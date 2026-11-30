#ifndef FALLOUT_COLLECTION_H_
#define FALLOUT_COLLECTION_H_

#include <string>
#include <vector>

namespace fallout {

// Fallout Classic: several games ("chapters") played as one. A host process
// owns the session and starts one engine process per chapter; switching hands
// over between two black windows, so the player never sees the desktop.
//
//   host:     --host <ini>
//   chapter:  <chapter dir>/fallout2-ce.exe --handoff --collection <ini>
//   title:    <title dir>/fallout2-ce.exe --handoff --collection <ini> --title
//
// The collection executable beside collection.ini (or --in-process <ini>)
// loads successive chapters into one window.
//
// Android has no host and one process at a time: the app starts the engine
// with --handoff --collection <ini> and --title or --chapter <id>, and a
// switch restarts the app into the next one.
//
// Protocol, one line per message, prefixed with "@@FC " because the engine's
// own debug output may share stdout:
//   chapter -> host: READY, SWITCH <id>, QUIT, NOTE <text> (logged only)
//   host -> chapter: SHOW, EXIT, FAIL

struct CollectionChapter {
    std::string id;
    std::string name;
    std::string when;
    std::string blurb;
    std::string dir; // relative to the collection root
};

// Reads --host/--collection/--handoff/--title and loads collection.ini. Call
// before anything else in main().
void collectionParseCommandLine(int argc, char** argv);

bool collectionIsHost();
bool collectionIsInProcess();
bool collectionEnterNextChapter(std::string& executable);
bool collectionIsHandoff();
bool collectionIsTitle();

// The folder this engine runs in, when it starts without a host to put it
// there (Android, where the app starts each chapter with --chapter <id> or
// --title); empty otherwise.
std::string collectionOwnDir();
std::string collectionClassicInterfaceDir();

// Chapter side: the host has gone away (closed or killed).
bool collectionHostGone();

// Host process entry point.
int collectionHostMain();

// Chapter side. Starts the reader for host commands.
void collectionStartIo();

// Tells the host this process is ready, keeps the (hidden, black) window
// hidden until the host says SHOW, then shows it in front.
void collectionWaitForShow();

// Asks the host to switch to another chapter ("title" for the title screen).
// The caller fades to black first. Shows the target's loading card and
// returns false on failure. In-process mode returns true to unwind the
// caller and let the outer loop load the queued chapter.
bool collectionSwitchTo(const std::string& id);

// Title screen: ends the whole session.
void collectionQuit();

// The chapters listed in collection.ini.
const std::vector<CollectionChapter>& collectionChapters();

// The chapter picked last time, kept in "Fallout Classic.ini" at the root.
std::string collectionLastChapter();
void collectionRememberChapter(const std::string& id);

} // namespace fallout

#endif /* FALLOUT_COLLECTION_H_ */
