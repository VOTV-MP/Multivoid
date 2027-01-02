// coop/building/roll_ask.h -- the guest's half of coop/building/roll_act, and what both halves share: the ops an ask carries,
// the drill's knobs and the counts. The host's half, coop/building/roll_act.cpp, takes this header; the guest's takes nothing
// of the host's.

#pragma once

#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>

namespace coop::roll_act {

// The op a request carries in verb[0].
inline constexpr uint8_t kOpLayHere = 1;   // Roll: lay on the floor under the roll, turned as the sender looks
inline constexpr uint8_t kOpLayAt = 2;     // Roll: lay at a place: six floats after the op, location then pitch, yaw, roll
inline constexpr uint8_t kOpTake = 1;      // Piece: take up
inline constexpr size_t kLayAtBytes = 1 + 6 * sizeof(float);
inline constexpr size_t kLayCandleBytes = kLayAtBytes + 1;  // a candle's lay: its model after the place

// Per tick, either role: the guest's lay under way (a role with none returns at once).
void Tick();

namespace dev {   // for the drills; compiled always, inert unless called
// The red arm (the config row roll_act_red) and the hold (roll_act_hold), each read once.
enum class Red : uint8_t { Off, AskOff, SurfaceOff, YawHost, ReachActor, OwnDropOff, MarkKept, SwallowOff, WaitOff, TypeOff };
bool RedIs(Red red);
enum class Hold : uint8_t { Off, Drop, Ask };
bool Holding(Hold hold);   // whether that hold is the armed one
void Release();            // the armed hold is off until Arm: a drill holds single legs of one launch
void Arm();                // the row's hold is on again

struct Counts {
    // The guest's: its own calls cancelled, hints said at a picker, drops made, asks sent, presses swallowed while a lay was
    // under way, clicks forgotten because the hand changed before the drop.
    uint32_t cancels = 0, hints = 0, drops = 0, asks = 0, swallowed = 0, forgotten = 0;
    // The host's: pieces laid and taken up, and this module's asks refused, by the reply's reason.
    uint32_t lays = 0, takes = 0;
    uint32_t refused[coop::net::kPropActReasons] = {};
    // The refusals that name their check: how many, those of the properties tool's lay apart, and the last one's words.
    uint32_t named = 0, toolRefused = 0;
    const char* why = "";
};
Counts Read();
void ToolRefused(const char* why);  // the host refused, or failed, to lay the roll a guest's properties tool set active
}  // namespace dev

}  // namespace coop::roll_act
