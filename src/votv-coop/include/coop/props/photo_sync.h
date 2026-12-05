// coop/props/photo_sync.h -- a printed photo shows the same picture on every peer; a client's print is the host's.
//
// The printer camera (prop_digcam_print_C; the digital camera, prop_digcam_C, only captures) prints the gallery's last
// capture into the save object's `photos_phys` at the same index and pockets a prop_photo_C named by it, whose loadImage
// shows photos_phys[index] (ue_wrap/actors/photo_store). The index was each save's own, so a photo crossing peers showed
// the receiver's picture of it. The camera in a hand is no world prop (coop/player/hand_item): the host judges the hand.

#pragma once

// The host's save owns every index, on PhotoAsk, PhotoGrant and PhotoImage (chunked, in parts), as a two-phase grant:
//   CLIENT -- its makePhoto is cancelled and asked of the host (PhotoAsk), its paper left in its pocket.
//   HOST   -- judges the ask per sender (alive, a printer camera in its hand, its queue's budget) and grants it, holding
//             a filing for that ask alone, or refuses it (PhotoGrant).
//   CLIENT -- granted, its own checkPaper takes the paper and its capture goes to the host (op 1, the ask's id); with no
//             paper the game's own makePhoto runs for its hint. Refused, nothing is taken.
//   HOST   -- files a granted capture in its gallery, so no host print takes its index, writes it to photos_phys and sends
//             it to every client naming the printer (op 2); a capture with no grant is dropped. Every picture its photo
//             copies load while a client is connected goes to every client.
//   CLIENT -- a picture is written at the host's index and every copy of it reloads; the printer spawns its photo there
//             and pockets it.

// A joiner's streamed world lacks a picture filed inside its join: the connect replay sends every printed one. A client's gallery keeps its own
// captures; the host's laptop shows a client's print after the next load; the flash is the taker's. Game thread.

#include <cstdint>

namespace coop::net {
class Session;
struct BlobChunkPayload;
struct PhotoAskPayload;
struct PhotoGrantPayload;
}  // namespace coop::net

namespace coop::photo_sync {

void Install(coop::net::Session* session);

// Settles the watches, serves the host's queues and files a print held for the host's own (see the .cpp).
void Tick();

// One chunk of a PhotoImage message (game thread, in the drain).
void OnChunk(coop::net::Session& session, const coop::net::BlobChunkPayload& chunk, int senderPeerSlot);

void OnAsk(int senderSlot, const coop::net::PhotoAskPayload& p);  // HOST
void OnGrant(const coop::net::PhotoGrantPayload& p);              // CLIENT

// HOST: the slot's connect replay: every printed picture in the host's save, to that slot alone.
void SendJoinSnapshotForSlot(int slot);

// A peer left: the parts it had half sent and its filing go.
void OnPeerGone(uint8_t slot);

void OnDisconnect();

// The lane's counts, for its drill (coop/dev/photo_tape_drill). Game thread.
namespace dev {
struct Counts {
    uint32_t asked = 0, ranLocal = 0, answered = 0, refusedHere = 0, noPaper = 0, sent = 0, pocketed = 0;  // CLIENT
    int32_t lastSentIndex = -1, lastPocketIndex = -1;                                                         // CLIENT
    uint32_t granted = 0, refused = 0, unasked = 0, filed = 0, published = 0;                                 // HOST
    uint8_t lastWhy = 0xFF, lastFiledSlot = 0;                                                                // HOST
    int32_t lastFiled = -1, lastPublished = -1;                                                               // HOST
};
Counts Read();
inline constexpr uint8_t kWhyNotHeld = 2;  // lastWhy's number for a hand with no printer camera
}  // namespace dev

}  // namespace coop::photo_sync
