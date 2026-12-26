// coop/dev/voice_engine_drill_detail.h -- co-located private header of the voice engine drill (coop/dev/voice_engine_drill.h).

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::voice_engine_drill::detail {

enum class Arm : uint8_t { Off, Near, Latency, Far, Return, Mute, Switch, Camcorder, RadioIndoor, Echo, Walls, WallsProbe,
                           Radio, RadioFar, RadioJam, JamEnds, JamProximity, HostRadio, JamNotice, RadioAway };
Arm ArmOf();
const char* ArmName();
inline bool IsRadioArm() { return ArmOf() >= Arm::Radio; }

constexpr int kSpeakerSlot = 1;   // the first client speaks; later clients are bystanders (but in radio_away all speak)
constexpr int kRadioBurst = 50;   // the radio arms' burst: exactly this many frames, then the stop marker

// The tone the speaker sends and the host reads (the voice_engine_tone_hz row, 3000 in every arm's args). The two peers each resolve the
// row for themselves, so the speaker says its value in a marker (ToneSend) and the host judges only once it has it and it is equal (ToneAgreed).
float ToneHz();

// The non-radio arms. ToneInit: the marker door opens, before the session is up. ToneSend: the speaker says its Hz, until it is sent.
// ToneAgreed: the host's gate: false until the speaker's word is here, and false with INVALID when it differs from the host's own.
void ToneInit();
void ToneSend(coop::net::Session& session);
bool ToneAgreed();
void ToneReset();

// A monotonic millisecond clock (steady_clock), any thread.
double NowMs();

// `[VOICE-ENGINE-DRILL]` log lines, and the one verdict: each is said once, and after it nothing runs.
void Info(const char* fmt, ...);
void Pass(const char* fmt, ...);
void Fail(const char* fmt, ...);
void Invalid(const char* fmt, ...);
bool Over();
void Rearm();

// The game's Master volume is a factor of every engine voice's gain: an arm that reads one says INVALID when it is not full. False with that said.
bool MasterFull(std::string& why);

// ---- the host's walk (voice_engine_drill_walk.cpp) ----

// The bearing from the speaker's puppet along which the host walks: a point inside the range and one beyond it, each reached by a
// NavMesh route from the one before. One bearing is tried per call.
struct Plan {
    ue_wrap::FVector in{}, out{};
};
enum class PlanState { Searching, Ready, None };
PlanState PlanStep(void* player, void* emitter, double rangeCm, Plan& plan);
void PlanReset();

// The walk to `to`, reached within `reachCm`. WalkState: 0 walking, 1 reached, 2 failed.
void WalkStart(const ue_wrap::FVector& to, float reachCm = 150.f);
int WalkState();
void WalkReset();

// ---- the camcorder arm (voice_engine_drill_camcorder.cpp) ----

// One tick of it. `spurtOpened` is true on the tick a new speaker spurt opens; `jamDropped` is the session's total of radio frames the jam
// has dropped. True once it has said its verdict.
bool CamcorderStep(void* player, bool spurtOpened, uint32_t jamDropped);
void CamcorderReset();

// ---- the radio arms (voice_engine_drill_radio.cpp) ----

// RadioInit: before the session is up, the markers' door opens. RadioHostTick: the host of a radio arm (the listener, or in host_radio the
// speaker). RadioClientTick: the first client (the speaker, or in host_radio the judge). RadioRestore: what the arm changed goes back.
void RadioInit();
void RadioHostTick(coop::net::Session& session);
void RadioClientTick(coop::net::Session& session);
void RadioRestore();
void RadioReset();
// The host's event of the jam arms: fired, the game's own count of it (-1 unread), and the console line that ends it.
bool FireKnocker();
int32_t GameCount();
bool RunScrape();

// ---- the arms of a player's own jam (voice_engine_drill_jam.cpp), entered from the radio arms' calls above ----

inline bool IsOwnJamArm() { return ArmOf() == Arm::JamNotice || ArmOf() == Arm::RadioAway; }
void JamInit();
void JamHostTick(coop::net::Session& session);
void JamClientTick(coop::net::Session& session);
void JamReset();

// ---- the radio_indoor arm (voice_engine_drill_indoor.cpp) ----

void IndoorHostTick(coop::net::Session& session);
void IndoorRestore();
void IndoorReset();

// ---- the walls arms (voice_engine_drill_walls.cpp) ----

// WallsHostTick: the host of `walls`. WallsProbeTick: `walls_probe`, a host alone, from its first tick in a session.
void WallsHostTick();
void WallsProbeTick();
void WallsRestore();
void WallsReset();

// ---- the echo arm (voice_engine_drill_echo.cpp) ----

// EchoBegin: the game's no-reverb effect goes on, before the baseline; false when it does not. EchoStep: one tick after a reference spurt's
// middle, whose level is `ref`; Again asks for another reference spurt, Done has said the verdict.
enum class Echo { Running, Again, Done };
bool EchoBegin(void* player);
Echo EchoStep(void* player, bool have, double m, double ref, double nowMs);
void EchoRestore();

// ---- the host (voice_engine_drill_host.cpp) ----

void HostTick(coop::net::Session& session);
void HostReset();
// What the host arm changed goes back (its rows, the speaker's volume); called at the verdict and at a session's end.
void Restore();

}  // namespace coop::dev::voice_engine_drill::detail
