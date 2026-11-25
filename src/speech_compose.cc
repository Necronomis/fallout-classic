#include "speech_compose.h"

#include <string>
#include <vector>

#include "debug.h"
#include "scripts.h"
#include "settings.h"

namespace fallout {

namespace {

struct ReplyPiece {
    int messageListId;
    int messageId;
    std::string text;
    std::string audio;
    bool censored;
};

// Pieces read since the last reply was set, in the order the script read
// them. Only the dialogue window's lines are noted: floats are not voiced.
std::vector<ReplyPiece> gNotedPieces;

// The pieces noted when the script set the current text reply.
std::vector<ReplyPiece> gReplyPieces;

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

    if (settings.sound.debug) {
        for (const ReplyPiece& piece : gReplyPieces) {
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

    return false;
}

} // namespace fallout
