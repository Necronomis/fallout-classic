#include "speech_compose.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "config.h"
#include "critter.h"
#include "db.h"
#include "debug.h"
#include "object.h"
#include "platform_compat.h"
#include "proto_types.h"
#include "scripts.h"
#include "settings.h"
#include "stat.h"

namespace fallout {

namespace {

struct ReplyPiece {
    int messageListId;
    int messageId;
    std::string text;
    std::string audio;
    bool censored;
};

// One recording to join: a piece's own, or a clip named in COMPOSE.INI.
struct ComposePart {
    std::string clip;
    std::string what;
};

// Pieces read since the last reply was set, in the order the script read
// them. Only the dialogue window's lines are noted: floats are not voiced.
std::vector<ReplyPiece> gNotedPieces;

// The pieces noted when the script set the current text reply.
std::vector<ReplyPiece> gReplyPieces;

const char* kOnes[] = {
    "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
    "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"
};

const char* kTens[] = {
    nullptr, nullptr, "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"
};

void composeLog(const char* format, const char* a = "", const char* b = "", const char* c = "")
{
    if (settings.sound.debug) {
        debugPrint(format, a, b, c);
    }
}

bool hasSpeakableText(const std::string& text)
{
    for (unsigned char ch : text) {
        if (isalnum(ch)) {
            return true;
        }
    }
    return false;
}

std::string trimmed(const std::string& text)
{
    size_t begin = 0;
    size_t end = text.size();
    while (begin < end && isspace(static_cast<unsigned char>(text[begin]))) {
        begin++;
    }
    while (end > begin && isspace(static_cast<unsigned char>(text[end - 1]))) {
        end--;
    }
    return text.substr(begin, end - begin);
}

bool composeIniPath(const char* headName, char* path, size_t size)
{
    char head[16];
    snprintf(head, sizeof(head), "%s", headName);
    char* sep = strchr(head, '.');
    if (sep != nullptr) {
        *sep = '\0';
    }
    snprintf(path, size, "SOUND\\SPEECH\\%s\\COMPOSE.INI", head);

    int fileSize;
    return dbGetFileSize(path, &fileSize) == 0;
}

void appendHundreds(int value, std::vector<std::string>& words)
{
    if (value >= 100) {
        words.push_back(kOnes[value / 100]);
        words.push_back("hundred");
        value %= 100;
    }

    if (value >= 20) {
        words.push_back(kTens[value / 10]);
        value %= 10;
        if (value != 0) {
            words.push_back(kOnes[value]);
        }
    } else if (value != 0) {
        words.push_back(kOnes[value]);
    }
}

// American English, the way a number is said aloud: 1250 is "one thousand
// two hundred fifty", with no "and".
std::vector<std::string> numberWords(long long value)
{
    std::vector<std::string> words;
    if (value < 0) {
        words.push_back("minus");
        value = -value;
    }

    if (value == 0) {
        words.push_back("zero");
        return words;
    }

    static constexpr struct {
        long long scale;
        const char* name;
    } kScales[] = {
        { 1000000000LL, "billion" },
        { 1000000LL, "million" },
        { 1000LL, "thousand" },
    };

    for (const auto& scale : kScales) {
        if (value >= scale.scale) {
            appendHundreds(static_cast<int>(value / scale.scale), words);
            words.push_back(scale.name);
            value %= scale.scale;
        }
    }

    appendHundreds(static_cast<int>(value), words);
    return words;
}

bool parseInteger(const std::string& text, long long* valuePtr)
{
    size_t index = 0;
    if (index < text.size() && text[index] == '-') {
        index++;
    }

    if (index == text.size() || text.size() - index > 10) {
        return false;
    }

    for (size_t i = index; i < text.size(); i++) {
        if (!isdigit(static_cast<unsigned char>(text[i]))) {
            return false;
        }
    }

    *valuePtr = strtoll(text.c_str(), nullptr, 10);
    return true;
}

// Splits the reply into the noted pieces it contains, in the order they were
// read, and the text between them, which is what the script put in. Pieces
// read for something else (an option, a display_msg) are not in the reply
// and are left out by taking the order that covers most of its text.
void matchPieces(const std::string& reply, const std::vector<ReplyPiece>& pieces, std::vector<int>& matchedPieces, std::vector<size_t>& matchedPositions)
{
    size_t pieceCount = pieces.size();
    size_t length = reply.size();
    std::vector<int> best((pieceCount + 1) * (length + 1), 0);
    auto at = [&](size_t piece, size_t position) -> int& {
        return best[piece * (length + 1) + position];
    };

    for (size_t piece = pieceCount; piece-- > 0;) {
        const std::string& text = pieces[piece].text;
        for (size_t position = 0; position <= length; position++) {
            int value = at(piece + 1, position);
            if (!text.empty()) {
                for (size_t found = reply.find(text, position); found != std::string::npos; found = reply.find(text, found + 1)) {
                    int taken = static_cast<int>(text.size()) + at(piece + 1, found + text.size());
                    if (taken > value) {
                        value = taken;
                    }
                }
            }
            at(piece, position) = value;
        }
    }

    size_t position = 0;
    for (size_t piece = 0; piece < pieceCount; piece++) {
        int value = at(piece, position);
        if (value == at(piece + 1, position)) {
            continue;
        }

        const std::string& text = pieces[piece].text;
        for (size_t found = reply.find(text, position); found != std::string::npos; found = reply.find(text, found + 1)) {
            if (static_cast<int>(text.size()) + at(piece + 1, found + text.size()) == value) {
                matchedPieces.push_back(static_cast<int>(piece));
                matchedPositions.push_back(found);
                position = found + text.size();
                break;
            }
        }
    }
}

class Composer {
public:
    Composer(Config* config, const std::vector<ReplyPiece>& pieces)
        : config(config)
        , pieces(pieces)
    {
    }

    // Works out the recordings the reply is spoken from. False when some
    // part of it has no recording.
    bool plan(const std::string& reply)
    {
        std::vector<int> matchedPieces;
        std::vector<size_t> matchedPositions;
        matchPieces(reply, pieces, matchedPieces, matchedPositions);
        if (matchedPieces.empty()) {
            composeLog("speech_compose: no noted piece is in the reply\n");
            return false;
        }

        for (int pieceIndex : matchedPieces) {
            const ReplyPiece& piece = pieces[pieceIndex];
            if (hasSpeakableText(piece.text) && titleClip(trimmed(piece.text)).empty()) {
                char listName[20];
                if (scriptsGetMessageListName(piece.messageListId, listName, sizeof(listName)) == -1) {
                    listName[0] = '\0';
                }
                lineKey = std::string(listName) + "." + std::to_string(piece.messageId);
                break;
            }
        }

        size_t position = 0;
        for (size_t index = 0; index < matchedPieces.size(); index++) {
            if (!planInserted(reply, position, matchedPositions[index])) {
                return false;
            }

            const ReplyPiece& piece = pieces[matchedPieces[index]];
            if (!planPiece(piece)) {
                return false;
            }
            position = matchedPositions[index] + piece.text.size();
        }

        return planInserted(reply, position, reply.size());
    }

    std::vector<ComposePart> parts;
    std::string lineKey;
    const ReplyPiece* onlyPiece = nullptr;
    int pieceParts = 0;

private:
    std::string titleClip(const std::string& text)
    {
        char* clip;
        if (!text.empty() && configGetString(config, "titles", text.c_str(), &clip) && clip[0] != '\0') {
            return clip;
        }
        return std::string();
    }

    bool addClip(const std::string& clip, const std::string& what)
    {
        if (clip.empty()) {
            composeLog("speech_compose: no clip for %s\n", what.c_str());
            return false;
        }
        parts.push_back({ clip, what });
        return true;
    }

    bool planPiece(const ReplyPiece& piece)
    {
        if (!hasSpeakableText(piece.text)) {
            return true;
        }

        std::string text = trimmed(piece.text);
        std::string title = titleClip(text);
        if (!title.empty()) {
            return addClip(title, "title \"" + text + "\"");
        }

        if (piece.censored) {
            composeLog("speech_compose: piece %s is censored\n", std::to_string(piece.messageId).c_str());
            return false;
        }

        if (piece.audio.empty()) {
            composeLog("speech_compose: piece %s has no speech tag\n", std::to_string(piece.messageId).c_str());
            return false;
        }

        onlyPiece = &piece;
        pieceParts++;
        return addClip(piece.audio, "piece " + std::to_string(piece.messageId));
    }

    bool planInserted(const std::string& reply, size_t begin, size_t end)
    {
        std::string raw = reply.substr(begin, end - begin);
        std::string text = trimmed(raw);
        if (!hasSpeakableText(text)) {
            return true;
        }

        if (text == critterGetName(gDude)) {
            return planName(text);
        }

        std::string title = titleClip(text);
        if (!title.empty()) {
            return addClip(title, "title \"" + text + "\"");
        }

        long long value;
        if (parseInteger(text, &value)) {
            for (const std::string& word : numberWords(value)) {
                if (!addNumberWord(word)) {
                    return false;
                }
            }

            // "$1200" is said "one thousand two hundred dollars".
            size_t before = begin + raw.find(text);
            if (before > 0 && reply[before - 1] == '$') {
                if (!addNumberWord(value == 1 ? "dollar" : "dollars")) {
                    return false;
                }
            }
            return true;
        }

        composeLog("speech_compose: no recording says \"%s\"\n", text.c_str());
        return false;
    }

    bool addNumberWord(const std::string& word)
    {
        char* clip;
        if (!configGetString(config, "numbers", word.c_str(), &clip) || clip[0] == '\0') {
            // A lone "dollar" may be read from the plural's clip.
            if (word != "dollar" || !configGetString(config, "numbers", "dollars", &clip) || clip[0] == '\0') {
                return addClip(std::string(), "number word \"" + word + "\"");
            }
        }
        return addClip(clip, "number word \"" + word + "\"");
    }

    // The player's typed name is shown, but said as the title this line's
    // data names, in its male or female form ("brother/sister").
    bool planName(const std::string& name)
    {
        char* value;
        if (!configGetString(config, "name", lineKey.c_str(), &value) && !configGetString(config, "name", "default", &value)) {
            composeLog("speech_compose: no title for the player's name on line %s\n", lineKey.c_str());
            return false;
        }

        std::string title = value;
        size_t slash = title.find('/');
        if (slash != std::string::npos) {
            bool female = critterGetStat(gDude, STAT_GENDER) == GENDER_FEMALE;
            title = female ? title.substr(slash + 1) : title.substr(0, slash);
        }
        title = trimmed(title);

        return addClip(titleClip(title), "the player's name as \"" + title + "\"");
    }

    Config* config;
    const std::vector<ReplyPiece>& pieces;
};

} // namespace

void speechComposeNotePiece(int messageListId, int messageId, const char* text)
{
    if (text == nullptr) {
        return;
    }

    ReplyPiece piece;
    piece.messageListId = messageListId;
    piece.messageId = messageId;
    piece.text = text;
    piece.censored = false;

    const char* audio = nullptr;
    int flags = 0;
    if (scriptsGetMessageSpeech(messageListId, messageId, &audio, &flags)) {
        if (audio != nullptr) {
            piece.audio = audio;
        }
        piece.censored = (flags & 0x01) != 0;
    }

    gNotedPieces.push_back(std::move(piece));
}

void speechComposeTakeReplyPieces()
{
    gReplyPieces = std::move(gNotedPieces);
    gNotedPieces.clear();
}

void speechComposeReset()
{
    gNotedPieces.clear();
    gReplyPieces.clear();
}

bool speechComposeSpeakReply(const char* replyText, const char* headName)
{
    // Pieces read after the reply was set belong to its options.
    gNotedPieces.clear();

    std::vector<ReplyPiece> pieces = std::move(gReplyPieces);
    gReplyPieces.clear();

    char path[COMPAT_MAX_PATH];
    if (pieces.empty() || !composeIniPath(headName, path, sizeof(path))) {
        return false;
    }

    if (settings.sound.debug) {
        for (const ReplyPiece& piece : pieces) {
            char listName[20];
            if (scriptsGetMessageListName(piece.messageListId, listName, sizeof(listName)) == -1) {
                listName[0] = '\0';
            }
            debugPrint("speech_compose: reply piece %s.%d [%s] \"%s\"\n",
                listName,
                piece.messageId,
                piece.audio.c_str(),
                piece.text.c_str());
        }
    }

    Config config;
    if (!configInit(&config)) {
        return false;
    }

    bool planned = false;
    std::vector<ComposePart> parts;
    if (configRead(&config, path, true)) {
        Composer composer(&config, pieces);
        planned = composer.plan(replyText);
        parts = composer.parts;
    }
    configFree(&config);

    if (!planned) {
        composeLog("speech_compose: the reply stays text: \"%s\"\n", replyText);
        return false;
    }

    if (settings.sound.debug) {
        for (const ComposePart& part : parts) {
            debugPrint("speech_compose: part %s: %s\n", part.what.c_str(), part.clip.c_str());
        }
    }

    return false;
}

} // namespace fallout
