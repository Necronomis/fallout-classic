#ifndef SPEECH_COMPOSE_H
#define SPEECH_COMPOSE_H

namespace fallout {

// A talking head's reply that the script builds from several message pieces
// with values put between them (`Reply(mstr(361) + party_price + mstr(1361))`)
// is spoken as one line when the head's speech folder has a COMPOSE.INI.

// True when the talking head on screen has a COMPOSE.INI. Its message
// pieces are then not spoken as they are read but with the reply they build.
bool speechComposeHoldsPieces();

// Notes a message piece the script read while the dialogue window is open.
void speechComposeNotePiece(int messageListId, int messageId, const char* text);

// The script set a text reply: the pieces read since the last reply are its.
void speechComposeTakeReplyPieces();

// The script set a message reply, or the dialogue ended: forget the pieces.
void speechComposeReset();

// The text reply is shown. Speaks it as one composed line and returns true,
// or returns false and changes nothing.
bool speechComposeSpeakReply(const char* replyText, const char* headName);

} // namespace fallout

#endif /* SPEECH_COMPOSE_H */
