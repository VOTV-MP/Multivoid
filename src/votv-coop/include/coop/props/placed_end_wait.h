// coop/props/placed_end_wait.h -- a prop this client placed and took back before the host's spawn of it arrived.
//
// Its destroy names the prop by key alone, since no element had reached this client. The host's spawn of it may already be
// on its way, and the key may name the next prop this client places by the time that spawn lands: bound by key, the dead
// element would take the new prop. The host answers every key-only end of a client with the element it ended, on the lane its
// spawns ride, so a spawn under that key that comes before the answer is judged by the answer: ended with it, or let through.
//
// CLIENT only. Game thread only.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
struct PropDestroyPayload;
struct PropSpawnPayload;
struct WireKey;
}  // namespace coop::net

namespace coop::props::placed_end_wait {

// This client sent a destroy that names `key` and no element.
void NoteKeyOnlyEnd(const coop::net::WireKey& key);

// The host's spawn: true when its key has an end unanswered, and the spawn is kept for the answer.
bool Hold(const coop::net::PropSpawnPayload& spawn);

// The host's answer (PropDestroyPayload::flags kAnswersKeyOnly). The spawn it ended is dropped; once no end of the key is
// unanswered, the other spawns kept under it are returned, in the order they came.
std::vector<coop::net::PropSpawnPayload> TakeAnswered(const coop::net::PropDestroyPayload& answer);

// The host ended element `eid` (any PropDestroy but an answer): true when a spawn of it was kept here, which is dropped, since that
// end does not come again. The end has nothing more to take then: its key may name a prop this client has placed since. A
// destroy by key alone is not judged here: the element it ended follows by its id.
bool OnElementEnded(uint32_t eid);

void Reset();

namespace dev {   // called only from src/coop/dev/placed_end_drill
// The spawns that met an unanswered end of their key since the process began: the kept ones, and under the red arm
// (placed_end_red=key) those that would have been.
uint32_t Met();
}  // namespace dev

}  // namespace coop::props::placed_end_wait
