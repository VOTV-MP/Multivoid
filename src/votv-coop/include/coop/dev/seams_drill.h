// coop/dev/seams_drill.h -- [dev] the seams drill: the five host signals of the held-item lane, each counted by its own
// subscriber and judged against what the client's own steps made happen (ini seams_drill=1, env VOTVCOOP_SEAMS_DRILL; BOTH
// peers; a red arm per signal in seams_red, read by the host's announcing code).
//
// The signals: the judged destroy (coop/props/remote_prop.h), the received profile (coop/items/player_inventory_sync.h), the
// store's new world (coop/player/player_profile_store.h), the accepted birth (coop/props/prop_drop_intent.h) and the
// slot's departure (coop/session/net_pump.h). The drill is a phase of the act drill (coop/dev/prop_act_drill.h): its rows
// are one client's own acts and the host judges every signal's count at the client's done line of each row, a line that rides
// the lane behind the messages the act sent; the last leg leaves and rejoins the client (mp.py --rejoin) and judges the
// departure: a second one or a wrong GUID fails when it is announced, a missing one at the rejoined client's first line.
// Every count is exact; a bound only says INVALID.

#pragma once

#include "coop/element/element.h"
#include "coop/net/protocol.h"

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>
#include <string>

namespace coop::dev::seams_drill {

// Boot, game thread: when seams_drill is set, subscribes the five counters. Before any world loads, so the store's first
// call in the host's world is seen; a no-op otherwise.
void Subscribe();

// True in the rejoined client's life: the rig starts it with VOTVCOOP_SEAMS_DRILL_REJOIN=1.
bool SecondLife();

// What the five subscribers have counted since boot. Family indexes: 0 Pocket, 1 Use, 2 Hold.
struct Counts {
    uint32_t before[3] = {0, 0, 0}, after[3] = {0, 0, 0}, destroyed[3] = {0, 0, 0};
    uint32_t otherFamily = 0;                 // a pair of any other family
    bool open = false;                        // a Before whose After has not come
    int openFamily = -1;
    coop::element::ElementId openEid = coop::element::kInvalidId;
    std::wstring key[3];                      // the key of the newest Before of each family

    uint32_t arrived = 0, stored = 0, same = 0, quarantined = 0, invalidGuid = 0;
    uint8_t lastArrivalSlot = 0;
    std::string lastArrivalGuid;

    uint32_t worldChanged = 0, lastSerial = 0;

    std::wstring watchKey;                    // the key the births are counted for: the first item the client held
    uint32_t birthWatched = 0;                // a DropIntent birth of watchKey from the client's slot
    uint32_t birthOther = 0;                  // any other DropIntent birth (the client's own spawns)
    uint32_t birthReel = 0;                   // a ReelEject birth
    ue_wrap::CachedObjRef birthActor;         // the actor of the newest watched birth

    uint32_t departed = 0;
    int lastDepartedSlot = -1;
    std::string lastDepartedGuid;

    uint32_t faults = 0;                      // an announce that broke its own contract
    std::string firstFault;
};

Counts& Get();

}  // namespace coop::dev::seams_drill
