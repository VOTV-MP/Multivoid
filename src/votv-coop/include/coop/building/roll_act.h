// coop/building/roll_act.h -- a guest lays and takes up rugs, posters, candles and garden faucets: two families of prop_act,
// both run on the host's copy. Roll (42) is a rug or poster roll laid on the floor under it, or at the place the guest's preview showed, and a
// candle stood where the guest looks (coop/building/laid_candle),
// a faucet put in the earth there (coop/building/laid_faucet); Piece
// (43) is a laid one taken up. The host never judges an item in a guest's hand: a click with a roll in the hand runs the
// game's own drop on the guest, the drop lane brings the roll to the host with its key and record, and the guest then asks
// the host to lay that roll, a prop of the host's world. A refusal leaves the roll on the floor for everyone.
//
// roll_act.cpp holds the watches, the families and the host's half; roll_ask.cpp the guest's half (coop/building/roll_ask.h).
// MTA bounds a place a client names by the range of the act (CGame.cpp:2529-2563) and gives a pickup itself
// (CPickup.cpp:379-520). Game thread.

#pragma once

#include "coop/building/roll_ask.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::roll_act {

// HOST, the properties tool's "active" on a rug roll, whose own body would lay it by the host's camera: whether `actor` is
// one; the place `slot` may lay it at, judged before the tool's setter runs (null, else why not for the log, `noRight` set
// for the host's right); and the lay itself, after which the roll is gone.
struct FloorPlace {
    ue_wrap::FVector location{};
    ue_wrap::FRotator rotation{};
};
bool IsRugRoll(void* actor);
const char* JudgeFloorLay(uint8_t slot, void* actor, FloorPlace& out, bool& noRight);
bool LayFloor(void* roll, const FloorPlace& place);

}  // namespace coop::roll_act
