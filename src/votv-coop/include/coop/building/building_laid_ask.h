// coop/building/building_laid_ask.h -- a client's put or take of a laid piece, asked of the host and granted in two phases.
//
// A held rug's placeFromHand, a held candle's, faucet kit's or sticker sheet's playerHandUse_LMB (a put), and a laid rug's,
// candle's, faucet's or sticker's action that takes it up (a take), are cancelled at their entry on a client and asked of the
// host (BuildPieceAsk): the put with the place the player's hit names, the take with the piece's building element id. The
// host queues a sender's asks at a bounded rate and judges each (a living sender, its reach of the place or the piece), then
// reserves the act for the asker and grants it (BuildPieceAnswer). Only then does the asker's own body run, as the game's
// does, which spends its held item or puts the piece's item in its hand; its done follows, a put's with the record of the
// piece it laid, which the asker's copy ends. The host lays that piece from the record inside the asker's feedback scope, or
// ends its own piece for a take, and the building lane tells every peer. A refused ask runs nothing on the asker, so its
// held item and the piece stay: it is answered with the reason, the game's refusal sound, and for a take the piece's state.
// A done the host did not grant is refused. A held spool's click (one light) and its right click (the string finished) are
// asked the same way, judged also by the spool the host holds in the sender's hand: the host lays the sender's string light by
// light and finishes it, and the asker's own string is its preview, ended at the finish. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct BlobChunkPayload;
struct BuildPieceAnswerPayload;
}  // namespace coop::net

namespace coop::building_laid_ask {

// Keep the session; the watches on the seams are driven by Tick. Idempotent.
void Install(coop::net::Session* session);

// Per pump tick: the watches settle; on the host each sender's queued asks are served.
void Tick();

// HOST: one chunk of a client's ask or done (ReliableKind::BuildPieceAsk).
void OnChunk(const coop::net::BlobChunkPayload& chunk, int senderSlot);

// CLIENT: the host's answer, its length and fields checked by the dispatcher.
void OnAnswer(const coop::net::BuildPieceAnswerPayload& p);

// The session ended or the world changed: the asks held and the grants reserved go.
void Clear();

// What the lane has done this session, which the laid pieces drill reads for its events. A read.
struct Counts {
    uint32_t received = 0;  // HOST: asks taken off the wire into a sender's queue
    uint32_t granted = 0;   // HOST: asks granted (a reservation made)
    uint32_t refused = 0;   // HOST: asks or dones refused
    uint32_t dones = 0;     // HOST: dones taken off the wire
    uint32_t laid = 0;      // HOST: puts done: the piece laid from the asker's record
    uint32_t taken = 0;     // HOST: takes done: its piece ended
    uint32_t lights = 0;    // HOST: lights laid on a sender's string
    uint32_t asked = 0;     // CLIENT: acts cancelled here and asked of the host
    uint32_t ran = 0;       // CLIENT: granted acts run on this copy and done sent
    uint32_t denied = 0;    // CLIENT: refusals answered
};
Counts Read();

namespace dev {
// [dev] CLIENT: a done no grant names, with `piece`'s record, sent by hand past the gate (the laid pieces drill's forged arm).
bool SendForgedDone(void* piece);
// [dev] HOST: the piece the last granted put laid here, or null.
void* LastLaid();
}  // namespace dev

}  // namespace coop::building_laid_ask
