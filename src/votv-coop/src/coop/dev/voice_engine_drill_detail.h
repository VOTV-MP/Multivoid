// coop/dev/voice_engine_drill_detail.h -- co-located private header of the voice engine drill (coop/dev/voice_engine_drill.h).

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::voice_engine_drill::detail {

enum class Arm : uint8_t { Off, Near, Latency, Far, Return, Mute, Switch, Camcorder };
Arm ArmOf();
const char* ArmName();

constexpr int kSpeakerSlot = 1;   // the first client speaks; later clients are bystanders

// The tone the speaker sends and the host reads (the voice_engine_tone_hz row, 3000 in every arm's args).
float ToneHz();

// A monotonic millisecond clock (steady_clock), any thread.
double NowMs();

// `[VOICE-ENGINE-DRILL]` log lines, and the one verdict: each is said once, and after it nothing runs.
void Info(const char* fmt, ...);
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Over();
void Rearm();

// ---- the host's walk (voice_engine_drill_walk.cpp) ----

// The bearing from the speaker's puppet along which the host walks: a point inside the range and one beyond it, each reached by a
// NavMesh route from the one before. One bearing is tried per call.
struct Plan {
    ue_wrap::FVector in{}, out{};
};
enum class PlanState { Searching, Ready, None };
PlanState PlanStep(void* player, void* emitter, double rangeCm, Plan& plan);
void PlanReset();

// The walk to `to`: 0 walking, 1 reached, 2 failed.
void WalkStart(const ue_wrap::FVector& to);
int WalkState();
void WalkReset();

// ---- the camcorder arm (voice_engine_drill_camcorder.cpp) ----

// One tick of it. `spurtOpened` is true on the tick a new speaker spurt opens. True once it has said its verdict.
bool CamcorderStep(void* player, bool spurtOpened);
void CamcorderReset();

// ---- the host (voice_engine_drill_host.cpp) ----

void HostTick(coop::net::Session& session);
void HostReset();
// What the host arm changed goes back (its rows, the speaker's volume); called at the verdict and at a session's end.
void Restore();

}  // namespace coop::dev::voice_engine_drill::detail
