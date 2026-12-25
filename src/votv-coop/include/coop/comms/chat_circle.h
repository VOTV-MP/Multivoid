// coop/comms/chat_circle.h -- who hears a line: a pure core over places, and its glue, which reads on the host where
// each player is. A SERVER RULE: the host decides with its own facts. A player hears a nearby line when both are within
// the channel's metres and can be seen; dead, ragdolled, seated or riding, a place is where the pose stream has them.

#pragma once

#include "coop/player/slot_count.h"

#include <cstdint>
#include <string>

namespace coop::chat_circle {

// Where a player is, in the engine's centimetres. Not `known` = heard by nobody nearby and hearing nobody else.
struct Place {
    bool  known = false;
    float x = 0.f, y = 0.f, z = 0.f;
};

// The slots that hear `speaker`, as a mask. 0 metres: every seated slot. Else the seated slots whose known place is
// within `metres`, the edge included, of the speaker's known place. The speaker always hears; a place that is not a
// number is not known. Pure.
uint32_t Hears(const Place (&places)[coop::players::kMaxPeers], uint32_t seated, int speaker, uint16_t metres);

// Somebody else is seated, and none who hears is one the speaker could see the name plate of. Pure.
bool NobodyNear(uint32_t hears, uint32_t seated, uint32_t plateHidden, int speaker);

// Why a slot's place is not known; `None` for a known one.
enum class Unknown : uint8_t { None, Hidden, NoPose, Stale };

// What the host knows of the players around one line.
struct Around {
    Place    places[coop::players::kMaxPeers];
    Unknown  unknown[coop::players::kMaxPeers] = {};
    uint64_t poseAgeMs[coop::players::kMaxPeers] = {};  // set for Stale
    uint32_t plateHidden = 0;                           // the slots that have hidden their name plate
};

// A guest's pose older than this gives no place.
inline constexpr uint64_t kPoseStaleMs = 2000;

// Host: the places of the slots in `slots`. The host's own is its local actor's; a guest's is where its pose stream has
// put its puppet. Neither is known while that player is hidden from the others. Game thread.
void Gather(uint32_t slots, Around* out);

// For the log: each seated slot the line did not reach, with why -- hidden, no pose, the age of a stale pose, the
// metres to the speaker, or no speaker when the speaker's place is not known. "nobody" when none was left out.
std::string LeftOut(const Around& around, uint32_t seated, uint32_t hears, int speaker);

// The pure core on made-up places. Run at each session start; prints `chat-circle selftest: ALL PASS (N checks)` or one
// `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_circle
