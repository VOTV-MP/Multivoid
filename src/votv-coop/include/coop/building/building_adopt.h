// coop/building/building_adopt.h -- a joiner binds its own copies of the host's building pieces.
//
// The joiner's world is a capture of the host's, so it already holds a copy of each piece the host had when the
// capture was cut, under the key the piece carried then. For each piece the host names (building_snapshot) the
// joiner finds its copy by that key in the key index's Building lane and binds it to the host's element id, as an NPC
// is adopted by its twin: one id per actor, the copy never replaced. A piece the host re-keyed when it made the row
// is found by the key it was found with, tried once the replay's end op has shown which keys the replay names
// itself. The index names one holder of a key and two copies can share a baked key, so the copies that carry it are
// read from the world: the host's piece takes the nearest to where it stands among those no other piece holds. A piece
// whose key the index cannot answer yet is retried when the index's table moves, and once more when the replay has ended
// and the load tail has settled; one that still cannot be answered, or that names no copy here, is logged and left:
// nothing is ever destroyed or spawned for want of an answer (spawning a piece the client lacks is the birth lane's).
// The host's `gone` for a key is looked up the same way and, on a copy, destroys it (building_join: a nail, or a wall,
// only while the watch that suppresses the nail's drop is live); an unanswered one waits and is left like a piece.
// Game thread.

#pragma once

#include "ue_wrap/core/types.h"  // FVector

#include <cstdint>
#include <string>

namespace coop::building_adopt {

// A `piece` op of the host's replay, checked by building_snapshot: `at` is where the host's piece stands.
void OnPiece(uint32_t eid, const std::wstring& key, const std::wstring& origKey, const std::wstring& cls,
             const ue_wrap::FVector& at);

// A `gone` op of the host's replay, checked by building_snapshot: the copy that carries `key` and stood at `at` is destroyed.
void OnGone(const std::wstring& key, const ue_wrap::FVector& at);

// The replay's end op: the pieces whose key read no copy are tried by the key they were found with.
void OnEnd();

// Per tick: a piece the index could not answer is asked again when its table has moved, and once after the end. A
// poll, because a parked birth that has waited out its bound ends its hold on a miss with no change of the table;
// it costs two counter reads while nothing is waiting. One retry asks every waiting piece after one catch-up of the
// object index, never one catch-up per piece.
void Tick();

// This client's world was announced to the host, the session ended, or the world changed: what waits is dropped.
void Reset();

}  // namespace coop::building_adopt
