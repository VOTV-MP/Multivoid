// coop/props/prop_act_request_detail.h -- what the client's half of prop_act shares between its two files: the ask and its
// pending record (prop_act_ask.cpp) and the host's answer, the replay and the commits (prop_act_replay.cpp). Co-located private
// header of coop/props/prop_act_request: not an API. Game thread.

#pragma once

#include "coop/props/prop_act_request.h"

#include <vector>

namespace coop::net { class Session; }

namespace coop::prop_act_request::detail {

// ---- prop_act_ask.cpp ----
Pending& Record();                    // the one pending record
void Close();                         // the record is closed
coop::net::Session* SessionPtr();     // the session Install was given, a host link or not
std::vector<Pending>& Wanted();        // the wanted-state asks pending, oldest first (a wanted family's Ask; replies and expiry are replay's)

// ---- prop_act_replay.cpp ----
void TickPending();   // the unsent commits, a parked replay (dev) and the 10 s bound of an open record
void ResetReplay();   // the unsent commits, the latch, the expired requests, the counters and the drill hooks cleared
void AddExpired(const Pending& rec, bool superseded);   // a request whose reply is still to come and is answered late; a superseded wanted ask is only counted

}  // namespace coop::prop_act_request::detail
