// coop/props/prop_act_port_dev.h -- [dev] what the families ported from Ghezra/Multivoid's prop verb lane count for their drill
// (coop/dev/prop_act_port_drill): the asks a client sent and the host's answers to them. Read only from src/coop/dev/; counted
// always. Game thread.
#pragma once

#include <cstdint>

namespace coop::prop_act_kit::dev {

struct Seen {
    uint32_t asked = 0;      // CLIENT: asks the ported families sent
    uint32_t replies = 0;    // CLIENT: answers to a HostRun family's ask
    uint32_t granted = 0;    // CLIENT: of those, granted
    uint32_t lastEid = 0;    // CLIENT: the element id the last answer named
};
Seen Read();
void NoteAsked();   // CLIENT: an ask sent (a family's, or the drill's own forged one through prop_act's request)

}  // namespace coop::prop_act_kit::dev
