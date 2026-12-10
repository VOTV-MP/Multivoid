// coop/props/prop_act_churn.h -- the butter churn's crank, pour and take, as two families of prop_act
// (coop/props/prop_act_families): the host's.
//
// The churn (prop_butterchurn_C) takes a held milk carton poured on it (playerUsedOn: the carton destroyed, `milkPercent` 100), is
// cranked by action 4 (its `speed` raised, its tick on), turns the milk to butter in its own tick, and gives the butter to the player
// whose action 7 takes it. A client's crank is cancelled where it enters and asked of the host (the crank family: the host runs
// the crank on its copy, beside whatever the slot has reserved), and told to every peer as an EVENT state, whose write on a copy
// is the BP's own crank. A pour and a take are two-phase (the pour and take family): the host judges and reserves, the asker's
// copy replays the body (the carton destroyed, the butter pocketed into its own inventory) and commits what came of it, and
// only then does the host change the churn. The churn's level state (its milk, and whether it holds butter) is the pour and take
// family's state kind: told at the pour, the take, each crank (the milk in the steps its signature tells apart) and the butter edge of
// the host's own tick, and in a joiner's snapshot. A joiner mid-crank sees the milk fall in those steps; its crank's speed is visual
// and per copy, and stands still on its copy until the next crank event: a named transient. The churn has no getData, so its record
// carries neither field and none is declared owned. Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_churn {

// The wire kinds of the churn's states: the crank is an event, the level is the churn's one level kind (switch 3).
inline constexpr uint8_t kCrankKind = 4;
inline constexpr uint8_t kLevelKind = 5;

// What this peer has done this session, which the [dev] churn drill reads for its events. A read.
struct Counts {
    // HOST
    uint32_t cranked = 0;      // a client's crank run on the host's copy
    uint32_t taken = 0;        // a take committed: the butter cleared
    uint32_t returned = 0;     // a take whose commit was 0: the butter kept, the asker's copy put back
    uint32_t poured = 0;       // a pour committed: the milk in
    uint32_t notPoured = 0;    // a pour whose commit was 0
    uint32_t tickSent = 0;     // the butter edge of the host's own tick, told to every client
    // CLIENT
    uint32_t askedCrank = 0;   // a crank cancelled here and asked of the host
    uint32_t askedPour = 0;    // a pour cancelled here and asked of the host
    uint32_t askedTake = 0;    // a take cancelled here and asked of the host
    uint32_t gateRan = 0;      // a crank, pour or take that ran on this copy unasked (the drill's red arm)
    uint32_t cranksSeen = 0;   // the host's crank events run on this copy
    uint32_t pocketed = 0;     // a granted take whose butter was pocketed
    uint32_t pocketFailed = 0; // a granted take whose butter was not
};
Counts Read();

// The rig's seam (the [dev] churn drill). SeedMilk: the host writes a churn's milk through the level state's own write and tells
// every client, as a pour's commit does; false for no churn, or off the host.
namespace dev {
bool SeedMilk(void* churn, float milk);
}  // namespace dev

}  // namespace coop::prop_act_churn
