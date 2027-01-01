// coop/dev/sound_drill_detail.h -- the sound drill's two halves, shared by its driver (sound_drill.cpp: the part protocol
// and the verdict) and its acts (sound_drill_acts.cpp and sound_drill_devices.cpp: what each peer does and judges in a part).
// Game thread.

#pragma once

#include "coop/session/rig_verdict.h"
#include "coop/world/sound_relay.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::sound_drill::detail {

inline constexpr const char* kHead = "[SOUND-DRILL] ";

enum class Arm : uint8_t { Hit, Knock, Far, HostWorld, Index, Grime, Tool, Near, Body, Device, Repair, Grill };

// ---- the driver ----

// The part's name, as the row sound_drill writes it.
const char* PartName(Arm arm);

// Ends the running part with what this peer found; the host's verdict follows from it.
void Decide(coop::rig_verdict::Outcome o, const char* fmt, ...);

// A new wait of the part begins: `phase` names what it waits for, should the wait's bound pass.
void Enter(const char* phase);

// What the sound relay has done on this peer since the part began.
coop::sound_relay::Counts PartCounts();

// `name` with the part's number, the form every mark of a part has; with `slot`, that client's own.
std::string PartMark(const char* name);
std::string PartMark(const char* name, int slot);

// The clients this run has: the host waits for no other.
int Clients();

// ---- the acts ----

// A new part: the stage, the tries and the heard word start over.
void BeginActs();

// One tick of this peer's work in the part: the host judges, client 1 acts, any other client listens.
void Act(coop::net::Session& session, Arm arm, bool host, int slot);

// The repair and grill parts' (sound_drill_devices.cpp): a new part, and a tick of the host's or client 1's.
void BeginDevices();
void ActDevice(coop::net::Session& session, Arm arm, bool host);

}  // namespace coop::dev::sound_drill::detail
