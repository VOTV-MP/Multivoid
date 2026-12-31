// coop/player/far_double.h -- the double: far off a friend stands and looks, in their own skin, while they are somewhere else; the
// radio is how to find out. One player sees it, on their machine alone: a body of this mod's own, with no collision, no name and no
// slot. The host chooses when, who sees it and whom they see (server rule world.doubles; coop/player/far_double_watch for how rare)
// among players who are awake in the common world and far from each other, so never for a player alone. It is no event of the
// game's: nothing of what an event stops (the radio, sleep, the save) stops for it.
//   FarDouble        host -> the viewer: stand this friend somewhere.
//   FarDoubleReport  the viewer -> host: it was seen, or no place was found and the host may choose again.
// The viewer's machine finds the place: 55 to 95 m off, on dry level ground with a clear line to it, outside the picture, and well
// off the way to the real friend. When it goes is Watch's. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
struct FarDoublePayload;
struct FarDoubleReportPayload;
}  // namespace coop::net

namespace coop::far_double {

void Tick(coop::net::Session& session);
// Both checked for their size by the dispatcher.
void OnOrder(const coop::net::FarDoublePayload& p);
void OnReport(const coop::net::FarDoubleReportPayload& p, int slot);
void OnDisconnect();

// [dev] Where it stands here now, false for none; what has come of the orders this machine had; the host sends one.
bool DrillPlace(ue_wrap::FVector& out);
struct Tally { int stood = 0, seen = 0, given = 0; };
Tally DrillTally();
bool DrillSend(int viewer, int friendSlot);

}  // namespace coop::far_double
