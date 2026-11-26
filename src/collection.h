#ifndef FALLOUT_COLLECTION_H_
#define FALLOUT_COLLECTION_H_

#include <string>
#include <vector>

namespace fallout {

// Fallout Classic: several games ("chapters") played as one. A host process
// owns the session and starts one engine process per chapter; switching hands
// over between two black windows, so the player never sees the desktop.
//
//   host:     "Fallout Classic.exe" next to collection.ini (or --host <ini>)
//   chapter:  <chapter dir>/fallout2-ce.exe --handoff
//   title:    <title dir>/fallout2-ce.exe --handoff --title <ini>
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

// Reads --host/--handoff/--title. Call before anything else in main().
void collectionParseCommandLine(int argc, char** argv);

bool collectionIsHost();
bool collectionIsHandoff();
bool collectionIsTitle();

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
// returns only if the switch failed; on success the host ends this process.
bool collectionSwitchTo(const std::string& id);

// Title screen: ends the whole session.
void collectionQuit();

// Collection data, loaded from collection.ini (title and host only).
bool collectionLoad(const char* iniPath);
const std::vector<CollectionChapter>& collectionChapters();
const std::string& collectionRoot();
std::string collectionPath(const std::string& relative);

// The chapter picked last time, kept in "Fallout Classic.ini" at the root.
std::string collectionLastChapter();
void collectionRememberChapter(const std::string& id);

} // namespace fallout

#endif /* FALLOUT_COLLECTION_H_ */
