// coop/props/prop_act_switch.h -- a store light's, the hot plate's, the beacon's, the smoke detector's and the arir lamp's switch,
// as a family of prop_act (coop/props/prop_act_families): the host's.
//
// A client's press of such a switch is cancelled where the player's verb enters and asked of the host as a WANTED state (on, and
// the hot plate's heat level): the host judges the sender's reach, the prop's own conditions and, for the smoke alarm, that a
// client may only ask it off, runs the prop's own body on its copy and tells every peer the result through the state kind
// (coop/props/prop_act_state). A joiner is sent every switch in the state snapshot. The spotlight's head is a child actor with no
// element id: its press, its judge and its state are its tripod's. Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_switch {

// The wire kind of the switch's state (chest 1, hive 2).
inline constexpr uint8_t kStateKind = 3;

// Per frame: a beacon whose copy did not take the host's state is offered it again, for a bounded number of tries (the beacon's
// animation end announces nothing).
void Tick();

// What this peer has done this session, which the [dev] switch drill reads for its events. A read.
struct Counts {
    uint32_t ran = 0;            // HOST: an ask whose body ran and left the prop in the asked state
    uint32_t unlanded = 0;       // HOST: an ask whose body ran and left the switch as it was (a refusal too)
    uint32_t clicks = 0;         // EITHER: a click played here at a prop another player's press switched (the host's own copy for a
                                 // client's ask, a client's copy for the host's state)
    uint32_t asked = 0;          // CLIENT: a press cancelled here and asked of the host
    uint32_t replies = 0;        // CLIENT: the host's answers to those asks, granted or refused
    uint32_t lastReplyEid = 0;   // CLIENT: the element id the last answer named
    uint32_t checkCancelled = 0; // CLIENT: the smoke detector's own fire check, cancelled (the first is said)
};
Counts Read();

}  // namespace coop::prop_act_switch
