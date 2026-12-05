// coop/dev/bury_drill_use.h -- the use half of the bury drill (coop/dev/bury_drill): the fill, fill_thrown and bury arms. The HOST digs a
// hole with the game's own spawn once the client is world-ready, and the CLIENT walks up to its copy with the director (never a teleport),
// takes its item into the hand and uses it on the hole the game's own way. Game thread. A bound only says INVALID.

#pragma once

#include <cstdint>
#include <initializer_list>

namespace coop::dev::bury_drill_use {

// The arms:
//   fill        a dirtball in the hand, the hole's own playerUsedOn (the call mainPlayer makes on what it looks at). The verb is asked of the
//               host (BuryAsk Use, the item's record behind it), which runs it with a copy in the puppet's hand. At the hole's end here
//               the arm asks a use of a hole the host never gave: the host's answer to it follows its Consumed on the ordered lane, and
//               is the point where the hand is judged. PASS when the dirtball is gone from the hand (the host's Consumed); FAIL when it
//               is still there, or no Consumed came. A refusal of the real use is INVALID, naming its reason. Red bury_consumed_off:
//               the host takes the item and never answers.
//   fill_thrown a dirtball thrown into the hole copy with the game's own throwHoldingProp, the camera turned to the hole. The client's
//               overlap is cancelled and asks the host (BuryAsk Fill) when the thrown ball is a host prop it mirrors; the host's own
//               overlap may fill it first. PASS when the hole's end applies, said with whether the ask was made. The hit is the client's
//               own overlap of the actor that left the hand; no overlap before the ball rests is INVALID (a missed throw). FAIL when the
//               ball overlapped, rests, the hole stands and the ask path has answered (refused, or never made). Red bury_fill_ask_off:
//               no ask; the end by the host's own physics is INVALID (the red proves nothing), the rest after an overlap is the FAIL.
enum class Mode : uint8_t { Fill, FillThrown, Bury };

// bury: a brick in the hand, used on the hole. The host's burial (the copy, the grab mound, buryItem) crosses as the prop lane's and a
// MoundRow, and bury_drill's own pulled arm continues: the client reports its prop copy hidden, the host digs the mound up with the game's
// own spawn, and the client's verdict is the copy shown with its collision on at the mound's end.

// CLIENT, every net-pump tick with one of the arms on.
void TickClient(Mode mode, uint64_t nowMs);

// HOST: a hole of the game's own spawn on ground the dig takes, at the first of `radiiCm` (each tried on twenty-four bearings round the
// host's player) where such ground stands within 200 cm of the player's height. False when none did. The bury drill's hole, and the
// hostile use arm's near hole and far hole.
bool StageHole(std::initializer_list<float> radiiCm);

// The session ended: both halves start over.
void OnDisconnect();

}  // namespace coop::dev::bury_drill_use
