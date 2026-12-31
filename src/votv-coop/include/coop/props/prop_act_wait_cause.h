// coop/props/prop_act_wait_cause.h -- what a client's ask waits for at the head of its queue on the host
// (coop/props/prop_act_host). In a header of its own: the judge, its log of a slow ask and the drills all name it.

#pragma once

#include <cstdint>

namespace coop::prop_act_host {

// Feedback: a HostRun verb waits for the asker's feedback seams
enum class WaitCause : uint8_t { NotReady, Reservation, NoBody, HeldKey, Feedback, Contents, kCount };

}  // namespace coop::prop_act_host
