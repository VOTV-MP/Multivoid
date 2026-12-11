// coop/props/record_bulk_sink.h -- the record type of the bulk transfer (coop/net/bulk, type kTypeRecord): a prop's save record
// or a container's contents too big for one blob, crossing as one stream. The sink is the props layer's own, beside the two lanes
// it serves (net/bulk does not depend on props), and registers from here as object_content registers its picture sink. Which lane
// a stream is for is its Begin's meta byte 0 (coop/props/record_feeder.h Lane); the key and the container come out of the body.
//
// The row: both ways, deflated on the worker, at most 512 KB raw (the bulk receiver's own inflate bound, the same number as each
// lane's), not before the world is up, and the Picture type's priority. A stream from a client to the host is held to 256 KB at its
// Begin, before a chunk. Validate (worker) parses only the lane's head; Apply (game thread, one heavy apply a tick) hands the body to the
// lane's own ingest, the same one a blob's chunks reach, so there is one apply per lane; an apply of a stream over 56 KB says how long
// it took. A record or contents for a prop that was destroyed here (by any route: the K2_DestroyActor seam tells the sink) and has not
// been born again is dropped and not parked: the park never expires, and a stream outlives the destroy that raced it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::props::record_bulk_sink {

// Registers the type's row. Once per session.
bool Install(coop::net::Session* session);

// A prop was destroyed here, this player's own or a peer's applied one: its key and element id are recorded, a record parked for it
// goes. Called by the destroy seam with the actor still readable, before the element is taken back; game thread.
void NoteDestroyed(void* actor, uint32_t eid);

// A prop of this key was born here: a stream for it is for a live prop again.
void NoteBorn(const std::wstring& key);

void OnDisconnect();

namespace dev {   // the bulk record drill (coop/dev/bulk_record_drill) reads the sink at a stream's apply
enum class Stage : uint8_t { Before, After };   // just before the lane's ingest of the body, and just after it
// Called on the game thread. `lane` is a record_feeder::Lane, `key` the record's key (empty for contents), `eid` the container's
// (0 for a record), `hash` the body's Fnv64; `ok` is the lane's ingest result at After (the record landed or parked), true at Before.
using Observer = void (*)(Stage stage, uint8_t lane, const std::wstring& key, uint32_t eid, size_t bytes, uint64_t hash, int slot, bool ok);
void SetObserver(Observer fn);
}  // namespace dev

}  // namespace coop::props::record_bulk_sink
