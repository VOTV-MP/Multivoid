// coop/photo/album_send.h -- what leaves this peer for the album: each other peer's ledger, the pictures streamed from it
// one at a time on the bulk transfer, its words, the pace, and the bulk type with its sink. A guest has one peer, the host;
// the host has one for each guest that is in its world. Private to coop/photo.

#pragma once

#include "coop/net/bulk/bulk_types.h"
#include "coop/net/protocol.h"

#include <cstdint>
#include <vector>

namespace coop::net { class Session; }

namespace coop::album_send {

// Who judges and takes a picture that arrives: the host's, for a guest's, and a guest's, for the host's.
struct Taker {
    coop::net::bulk::Reason (*admit)(int slot, uint32_t number, uint32_t bytes);                   // net thread
    bool (*check)(int slot, const std::vector<uint8_t>& jpeg, bool& headerMatches);                // worker
    bool (*take)(int slot, uint32_t connection, uint32_t number, std::vector<uint8_t>&& jpeg,
                 bool headerMatches);                                                              // game
    void (*refused)(int slot, uint32_t number);  // game: a stream ended busy or refused before `take`; 0 if unread
};
void SetHostTaker(const Taker* taker);
void SetGuestTaker(const Taker* taker);

// Registers the bulk type. Game thread, as everything below.
void Install(coop::net::Session* session);

// The ledger of `slot`'s present occupant, started empty when it is not there. A guest's ledger of the host (slot 0) is
// also started by the first thing owed to it.
void Open(int slot);
void Close(int slot);
void CloseAll();
bool AnyOpen();

enum class What : uint8_t { Picture, Printed, Deleted };
void Owe(int slot, What what, uint32_t number);
// To every open peer but the one on connection `exceptConnection` (0: none excepted).
void OweAll(What what, uint32_t number, uint32_t exceptConnection = 0);
void Drop(int slot, uint32_t number);

// The next picture and the words of every ledger, at their pace. Idle when no ledger owes anything.
void Pump(coop::net::Session& session);
bool Idle();

// One word message now: AlbumAsk on a guest, AlbumState on the host. False when it was not delivered.
bool SendWords(coop::net::Session& session, int slot, coop::net::AlbumOp op, const uint32_t* numbers, int count);

// [dev] The drill's: no picture starts while held; and a stream of the given bytes under `number`, outside any ledger.
void SetHeld(bool held);
bool SendLoose(int slot, uint32_t number, std::vector<uint8_t>&& jpeg);

}  // namespace coop::album_send
