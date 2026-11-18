// coop/building/building_adopt.h -- a joiner binds its own copies of the host's building pieces. The joiner's world is a capture of the host's, so it already holds a copy of each piece the host had when the
// capture was cut, under the key the piece carried then. For each piece the host names (building_snapshot) the
// joiner finds its copy by that key in the key index's Building lane and binds it to the host's element id, as an NPC
// is adopted by its twin: one id per actor, the copy never replaced. A piece the host re-keyed when it made the row
// is found by the key it was found with, tried once the replay's end op has shown which keys the replay names
// itself. The index names one holder of a key and two copies can share a baked key, so the copies that carry it are
// read from the world: the host's piece takes the nearest to where it stands among those no other piece holds. A piece
// whose key the index cannot answer yet is retried when the index's table moves, and once more when the replay has ended
// and the load tail has settled; one that still cannot be answered, or that names no copy here, is logged and left.
// Nothing is destroyed or spawned here for want of an answer: Resolution says how each piece came out, and spawning the
// ones that found no copy is building_apply's, on that word.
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
// object index, never one catch-up per piece. Also the pump's one call into the building lane's own per-tick work
// (building_lifecycle::Tick).
void Tick();

// How the host's piece `eid` came out of the replay in progress or the last one. Bound: its copy is bound to the id.
// Lacking: no copy here answered to its key. Pending: still being looked up. Refused: a copy answers to it that was not
// bound (another class, or every copy held by another piece). Unresolved: the key index never answered. Unknown: no op of
// this replay named it (a piece born after it).
enum class Resolution : uint8_t { Unknown, Bound, Lacking, Pending, Refused, Unresolved };
Resolution ResolutionOf(uint32_t eid);

// Whether the host's replay has settled: its end op arrived and nothing is being looked up. False again at the first op
// of the next replay and after Reset.
bool ReplaySettled();

// The one lane that acts on the settle (building_apply) registers here; called once per replay, where the settle is said.
// Survives Reset. A second call replaces the first.
void OnReplaySettled(void (*fn)());

// A piece born after the replay, named by a live op: the same lookup as a replay's piece, by the key it carries, with no
// part in the replay's counts, queues or settle. Returns how it came out and records it for ResolutionOf; Pending is no
// answer yet (nothing is recorded: the caller asks again).
Resolution AdoptLive(uint32_t eid, const std::wstring& key, const std::wstring& cls, const ue_wrap::FVector& at);

// This client's world was announced to the host, the session ended, or the world changed: what waits is dropped.
void Reset();

}  // namespace coop::building_adopt
