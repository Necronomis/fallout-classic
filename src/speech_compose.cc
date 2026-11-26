#include "speech_compose.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "art.h"
#include "audio.h"
#include "config.h"
#include "critter.h"
#include "db.h"
#include "debug.h"
#include "game_dialog.h"
#include "game_sound.h"
#include "lips.h"
#include "object.h"
#include "platform_compat.h"
#include "proto_types.h"
#include "scripts.h"
#include "settings.h"
#include "stat.h"

namespace fallout {

namespace {

// The format a composed line is joined in: what the speech pipeline writes,
// and the rate the lip markers of Interplay's speech count in.
constexpr int kComposeSampleRate = 22050;

// Each join overlaps the parts by this much, fading one out and the next in.
constexpr int kCrossfadeSamples = kComposeSampleRate / 100;

// What a recording may be before it is taken for a damaged file: resampling
// a low rate multiplies its size, and all of it is decoded into memory.
constexpr int kMinSampleRate = 4000;
constexpr int kMaxSampleRate = 192000;
constexpr long kMaxDecodedBytes = 64L * 1024 * 1024;

constexpr const char* kSpeechExtensions[] = { "WAV", "OGG", "ACM" };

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

struct DecodedPart {
    std::vector<short> samples;
    std::vector<unsigned char> phonemes;
    // Positions in bytes of `samples`, phonemes.size() + 1 of them.
    std::vector<int> positions;
};

// Pieces read since the last reply was set, in the order the script read
// them. Only the dialogue window's lines are noted: floats are not voiced.
std::vector<ReplyPiece> gNotedPieces;

// The pieces noted when the script set the current text reply.
std::vector<ReplyPiece> gReplyPieces;

std::string gHeldHeadName;
bool gHeldHeadHasCompose = false;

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

bool readLip(const char* path, DecodedPart* part)
{
    File* stream = fileOpen(path, "rb");
    if (stream == nullptr) {
        return false;
    }

    int header[8];
    char name[8];
    char extension[4];
    bool ok = fileReadInt32List(stream, header, 8) == 0
        && header[0] == 2
        && fileReadFixedLengthString(stream, name, 8) == 0
        && fileReadFixedLengthString(stream, extension, 4) == 0;

    int phonemeCount = ok ? header[5] : 0;
    int markerCount = ok ? header[7] : 0;
    ok = ok && phonemeCount > 0 && markerCount > 1 && phonemeCount <= 100000 && markerCount <= 100001;

    std::vector<unsigned char> phonemes(ok ? phonemeCount : 0);
    for (int index = 0; ok && index < phonemeCount; index++) {
        ok = fileReadUInt8(stream, &(phonemes[index])) == 0;
    }

    std::vector<int> positions;
    for (int index = 0; ok && index < markerCount; index++) {
        int marker;
        int position;
        ok = fileReadInt32(stream, &marker) == 0 && fileReadInt32(stream, &position) == 0;
        positions.push_back(position);
    }

    fileClose(stream);
    if (!ok) {
        return false;
    }

    // Phoneme i shows from marker i to marker i + 1, as lipsTicker plays it.
    int shown = std::min(phonemeCount, markerCount - 1);
    part->phonemes.assign(phonemes.begin(), phonemes.begin() + shown);
    positions.resize(shown + 1);
    part->positions = positions;
    return true;
}

// Decodes a recording through the engine's audio layer (WAV, OGG, ACM) into
// 22050 Hz mono 16-bit. Other rates are resampled linearly and stereo is
// averaged; the factor the length changed by is returned for the markers.
bool decodeAudio(const char* path, DecodedPart* part, double* scalePtr)
{
    AudioFileInfo info = { 1, kComposeSampleRate, 16 };
    bool memoryBacked = true;
    int handle = audioOpen(path, &info, &memoryBacked);
    if (handle == -1) {
        return false;
    }

    long size = audioGetSize(handle);
    if (size <= 0 || size > kMaxDecodedBytes) {
        audioClose(handle);
        return false;
    }

    std::vector<unsigned char> bytes(size);
    int read = audioRead(handle, bytes.data(), static_cast<unsigned int>(size));
    audioClose(handle);

    if (info.bitsPerSample != 16
        || info.sampleRate < kMinSampleRate
        || info.sampleRate > kMaxSampleRate
        || (info.channels != 1 && info.channels != 2)
        || read <= 0) {
        return false;
    }

    int channels = info.channels;
    size_t frames = static_cast<size_t>(read) / (2 * channels);
    std::vector<short> mono(frames);
    for (size_t frame = 0; frame < frames; frame++) {
        int sum = 0;
        for (int channel = 0; channel < channels; channel++) {
            short sample;
            memcpy(&sample, bytes.data() + (frame * channels + channel) * 2, 2);
            sum += sample;
        }
        mono[frame] = static_cast<short>(sum / channels);
    }

    if (info.sampleRate == kComposeSampleRate) {
        part->samples = std::move(mono);
    } else {
        size_t outFrames = static_cast<size_t>(static_cast<double>(frames) * kComposeSampleRate / info.sampleRate + 0.5);
        part->samples.resize(outFrames);
        double step = static_cast<double>(info.sampleRate) / kComposeSampleRate;
        for (size_t index = 0; index < outFrames; index++) {
            double source = index * step;
            size_t left = static_cast<size_t>(source);
            if (left + 1 >= frames) {
                part->samples[index] = frames > 0 ? mono[frames - 1] : 0;
            } else {
                double t = source - left;
                part->samples[index] = static_cast<short>(mono[left] * (1.0 - t) + mono[left + 1] * t);
            }
        }
    }

    *scalePtr = static_cast<double>(part->samples.size() * 2) / read;
    return !part->samples.empty();
}

bool loadPart(const char* headName, const ComposePart& composePart, int index, DecodedPart* part)
{
    char base[COMPAT_MAX_PATH];
    snprintf(base, sizeof(base), "SOUND\\SPEECH\\%s\\%s", headName, composePart.clip.c_str());

    char audioPath[COMPAT_MAX_PATH + 8];
    bool found = false;
    for (const char* extension : kSpeechExtensions) {
        snprintf(audioPath, sizeof(audioPath), "%s.%s", base, extension);
        int fileSize;
        if (dbGetFileSize(audioPath, &fileSize) == 0) {
            found = true;
            break;
        }
    }

    char lipPath[COMPAT_MAX_PATH + 8];
    snprintf(lipPath, sizeof(lipPath), "%s.LIP", base);

    if (!found) {
        composeLog("speech_compose: %s has no recording %s\n", composePart.what.c_str(), base);
        return false;
    }

    double scale = 1.0;
    if (!decodeAudio(audioPath, part, &scale)) {
        composeLog("speech_compose: could not decode %s\n", audioPath);
        return false;
    }

    if (!readLip(lipPath, part)) {
        composeLog("speech_compose: %s has no usable %s\n", composePart.what.c_str(), lipPath);
        return false;
    }

    int end = static_cast<int>(part->samples.size() * 2);
    for (int& position : part->positions) {
        position = static_cast<int>(std::clamp(position * scale + 0.5, 0.0, static_cast<double>(end))) & ~1;
    }
    part->positions.back() = end;

    if (settings.sound.debug) {
        debugPrint("speech_compose: part %d %s: %s, %d bytes, %d phonemes\n",
            index,
            composePart.what.c_str(),
            audioPath,
            end,
            static_cast<int>(part->phonemes.size()));
    }

    return true;
}

} // namespace

bool speechComposeHoldsPieces()
{
    char headName[16];
    if (!gGameDialogHeadFrmId.valid() || artCopyFileName(gGameDialogHeadFrmId, headName) == -1) {
        return false;
    }

    if (gHeldHeadName != headName) {
        char path[COMPAT_MAX_PATH];
        gHeldHeadName = headName;
        gHeldHeadHasCompose = composeIniPath(headName, path, sizeof(path));
    }

    return gHeldHeadHasCompose;
}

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
    const ReplyPiece* onlyPiece = nullptr;
    int pieceParts = 0;
    if (configRead(&config, path, true)) {
        Composer composer(&config, pieces);
        planned = composer.plan(replyText);
        parts = composer.parts;
        onlyPiece = composer.onlyPiece;
        pieceParts = composer.pieceParts;
    }
    configFree(&config);

    if (!planned) {
        composeLog("speech_compose: the reply stays text: \"%s\"\n", replyText);
        return false;
    }

    if (parts.empty()) {
        return false;
    }

    // A reply that is one recorded piece and nothing said besides it plays
    // that piece as it would have been played when it was read.
    if (parts.size() == 1 && pieceParts == 1) {
        gameDialogStartLips(onlyPiece->audio.c_str());
        return false;
    }

    std::vector<DecodedPart> decoded(parts.size());
    for (size_t index = 0; index < parts.size(); index++) {
        if (!loadPart(headName, parts[index], static_cast<int>(index), &(decoded[index]))) {
            composeLog("speech_compose: the reply stays text: \"%s\"\n", replyText);
            return false;
        }
    }

    std::vector<short> samples;
    std::vector<unsigned char> phonemes;
    std::vector<SpeechMarker> markers;
    for (DecodedPart& part : decoded) {
        size_t overlap = 0;
        if (!samples.empty()) {
            overlap = std::min<size_t>(kCrossfadeSamples, std::min(samples.size(), part.samples.size()) / 2);
        }

        size_t start = samples.size() - overlap;
        for (size_t index = 0; index < overlap; index++) {
            double t = static_cast<double>(index + 1) / (overlap + 1);
            samples[start + index] = static_cast<short>(samples[start + index] * (1.0 - t) + part.samples[index] * t);
        }
        samples.insert(samples.end(), part.samples.begin() + overlap, part.samples.end());

        int offset = static_cast<int>(start * 2);
        for (size_t index = 0; index < part.phonemes.size(); index++) {
            int position = part.positions[index] + offset;
            if (!markers.empty() && position < markers.back().position) {
                position = markers.back().position;
            }
            phonemes.push_back(part.phonemes[index]);
            markers.push_back({ 1, position });
        }
    }

    int audioSize = static_cast<int>(samples.size() * 2);
    markers.push_back({ 1, audioSize });

    if (lipsLoadComposed(headName, "COMPOSED", phonemes.data(), static_cast<int>(phonemes.size()), markers.data(), static_cast<int>(markers.size()), reinterpret_cast<unsigned char*>(samples.data()), audioSize, kComposeSampleRate) == -1
        || lipsStart() == -1) {
        lipsFree();
        return false;
    }

    if (settings.sound.debug) {
        debugPrint("speech_compose: speaking %d parts as one line, %d bytes, %d phonemes\n",
            static_cast<int>(parts.size()),
            audioSize,
            static_cast<int>(phonemes.size()));
    }

    return true;
}

} // namespace fallout
