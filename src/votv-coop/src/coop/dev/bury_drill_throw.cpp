// coop/dev/bury_drill_throw.cpp -- see coop/dev/bury_drill_throw.h.

#include "coop/dev/bury_drill_throw.h"

#include "coop/dev/bury_drill_dig.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_throw_client.h"
#include "coop/world/bury/bury_throw_host.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::bury_drill_throw {
namespace {

namespace RV  = coop::rig_verdict;
namespace PS  = harness::autotest::peer_signal;
namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace sg  = ue_wrap::script_gate;
namespace BTC = coop::bury_throw_client;
namespace BTH = coop::bury_throw_host;

constexpr const char* kTag = "bury-drill";
constexpr const char* kRestMark = "bury_throw_rest";   // the host's: where its ball was born and where it came to rest, as one line
constexpr float kSkyPitchDeg = 70.f;                    // the camera looks this far above the horizon: the dig's trace finds no ground
constexpr float kSkyReachedDeg = 45.f;                  // the camera has turned this far: the swing may start
constexpr float kRestCmPerS = 5.f;                      // a ball slower than this is at rest
constexpr int kRestPolls = 8;                           // consecutive host polls at rest (the settle of a body, not a wait on a verdict)
constexpr size_t kNotifyMax = 12;

// The dig montage's notify body, watched on the local player for the order of the swing's notifies (the lane's own watch of it is
// coop/world/bury/bury_dig_client, which reads only "dig").
UE_FACT_FN(kRowNotify, "bury_drill", L"mainPlayer_C", L"OnNotifyBegin_810D1C624C726801D77BDDB22791052F", Declared);
constexpr int kTagNotify = 0x4244544E;   // 'BDTN'

// ---- client ----

enum class Phase : uint8_t { Start, Aim, Swing, Wait, Done };
Phase g_phase = Phase::Start;
bool g_hooked = false, g_watched = false;
R::ParamOffset g_nameOff{L"NotifyName"};
uint64_t g_swingMs = 0;
struct Notify { std::wstring name; uint64_t ms; };
Notify g_notifies[kNotifyMax];
size_t g_notifyCount = 0;
bool g_endSeen = false, g_throwSeen = false, g_refused = false;
uint8_t g_refusedReason = 0;
uint32_t g_requestId = 0;
float g_place[3] = {}, g_vel[3] = {};
uint32_t g_holesAfter = 0;

// mainPlayer's `animation` bool: true from the swing's montage start to its "end" notify (mainPlayer.cpp:2398, :2447, :2452).
bool Swinging(void* me) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(R::ClassOf(me), L"animation", off, mask)) return false;
    return (static_cast<const uint8_t*>(me)[off] & mask) != 0;
}

void Say(RV::Outcome o, const char* text) {
    g_phase = Phase::Done;
    RV::Say(kTag, o, "throw_measure: %s", text);
}

sg::Verdict OnNotifyPre(const sg::Call& call) {
    if (g_phase != Phase::Wait || !call.object || call.object != coop::players::Registry::Get().Local()) return sg::Verdict::Run;
    const int32_t off = g_nameOff.Of(call.function);
    if (off < 0 || !call.locals) return sg::Verdict::Run;
    R::FName n{};
    std::memcpy(&n, call.locals + off, sizeof(n));
    const std::wstring name = R::ToString(n);
    const uint64_t at = coop::net::NowMs() - g_swingMs;
    if (g_notifyCount < kNotifyMax) g_notifies[g_notifyCount++] = {name, at};
    if (name == L"end") g_endSeen = true;
    UE_LOGI("bury-drill: throw_measure: notify '%ls' %llu ms after the swing", name.c_str(), static_cast<unsigned long long>(at));
    return sg::Verdict::Run;
}

void OnThrow(uint32_t requestId, const float (&place)[3], const float (&vel)[3]) {
    if (g_phase != Phase::Wait) return;
    g_throwSeen = true;
    g_requestId = requestId;
    std::memcpy(g_place, place, sizeof(g_place));
    std::memcpy(g_vel, vel, sizeof(g_vel));
    const double mag = std::sqrt(static_cast<double>(vel[0]) * vel[0] + static_cast<double>(vel[1]) * vel[1] + static_cast<double>(vel[2]) * vel[2]);
    UE_LOGI("bury-drill: throw_measure: the throw: request %u (0: not asked), from %.0f %.0f %.0f, NewVel %.0f %.0f %.0f, %.0f cm/s, %llu ms after the swing",
            requestId, static_cast<double>(place[0]), static_cast<double>(place[1]), static_cast<double>(place[2]), static_cast<double>(vel[0]),
            static_cast<double>(vel[1]), static_cast<double>(vel[2]), mag, static_cast<unsigned long long>(coop::net::NowMs() - g_swingMs));
}

void OnAnswer(uint32_t requestId, uint8_t reason) {
    if (g_phase != Phase::Wait || requestId != g_requestId || g_requestId == 0) return;
    g_refused = true;
    g_refusedReason = reason;
}

void Hook() {
    if (!g_hooked) {
        g_hooked = true;
        BTC::SetThrowHook(&OnThrow);
        BTC::SetAnswerHook(&OnAnswer);
    }
    if (!g_watched) g_watched = sg::WatchName(kRowNotify, kTagNotify, &OnNotifyPre, nullptr);
}

void SayMeasured(const std::string& host) {
    std::string order;
    for (size_t i = 0; i < g_notifyCount; ++i) {
        char one[96];
        std::snprintf(one, sizeof(one), "%s%ls@%llums", i ? " " : "", g_notifies[i].name.c_str(), static_cast<unsigned long long>(g_notifies[i].ms));
        order += one;
    }
    const double mag = std::sqrt(static_cast<double>(g_vel[0]) * g_vel[0] + static_cast<double>(g_vel[1]) * g_vel[1] + static_cast<double>(g_vel[2]) * g_vel[2]);
    UE_LOGI("bury-drill: throw_measure: measured: notifies [%s]; the throw %u from %.0f %.0f %.0f with NewVel %.0f %.0f %.0f (%.0f cm/s); second hole %s; "
            "the host's ball: %s",
            order.c_str(), g_requestId, static_cast<double>(g_place[0]), static_cast<double>(g_place[1]), static_cast<double>(g_place[2]),
            static_cast<double>(g_vel[0]), static_cast<double>(g_vel[1]), static_cast<double>(g_vel[2]), mag, g_holesAfter != 0 ? "YES" : "no",
            host.c_str());
    g_phase = Phase::Done;
}

// ---- host ----

ue_wrap::CachedObjRef g_ball;
ue_wrap::FVector g_born{}, g_last{};
bool g_hostHooked = false, g_marked = false;
int g_restPolls = 0, g_polls = 0;
uint8_t g_slot = 0;

void OnGrant(uint8_t slot, uint32_t requestId, void* ball, const ue_wrap::FVector& at, const ue_wrap::FVector& vel) {
    if (g_ball.Alive()) return;   // one throw is measured
    g_ball.Set(ball);
    g_slot = slot;
    g_born = g_last = at;
    UE_LOGI("bury-drill: throw_measure: the host granted request %u: ball %p born at %.0f %.0f %.0f with %.0f %.0f %.0f", requestId, ball,
            static_cast<double>(at.X), static_cast<double>(at.Y), static_cast<double>(at.Z), static_cast<double>(vel.X), static_cast<double>(vel.Y),
            static_cast<double>(vel.Z));
}

void MarkRest(const char* how) {
    ue_wrap::FVector thrower{};
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(g_slot);
    const bool read = rp && rp->valid() && E::TryGetActorLocation(rp->GetActor(), thrower);
    const float dx = g_last.X - thrower.X, dy = g_last.Y - thrower.Y, dz = g_last.Z - thrower.Z;
    char line[400];
    std::snprintf(line, sizeof(line),
                  "born %.0f %.0f %.0f; %s at %.0f %.0f %.0f after %d polls; thrower %.0f %.0f %.0f%s; from the thrower %.0f %.0f %.0f (%.0f cm, %.0f cm horizontal)",
                  static_cast<double>(g_born.X), static_cast<double>(g_born.Y), static_cast<double>(g_born.Z), how, static_cast<double>(g_last.X),
                  static_cast<double>(g_last.Y), static_cast<double>(g_last.Z), g_polls, static_cast<double>(thrower.X), static_cast<double>(thrower.Y),
                  static_cast<double>(thrower.Z), read ? "" : " (unread)", static_cast<double>(dx), static_cast<double>(dy), static_cast<double>(dz),
                  std::sqrt(static_cast<double>(dx) * dx + static_cast<double>(dy) * dy + static_cast<double>(dz) * dz),
                  std::sqrt(static_cast<double>(dx) * dx + static_cast<double>(dy) * dy));
    UE_LOGI("bury-drill: throw_measure: the host's ball: %s", line);
    PS::Mark(kRestMark, line);
    g_marked = true;
}

}  // namespace

void TickClient(void* me, uint64_t) {
    if (g_phase == Phase::Done) return;
    if (g_phase == Phase::Start) {
        g_phase = Phase::Aim;
        Hook();
    }
    if (!g_watched) Hook();   // the name watch registers once the gate is up
    if (g_phase == Phase::Aim && Swinging(me)) return;   // the first swing's montage is still playing: its remaining notifies are not the second swing's
    const ue_wrap::FRotator cam = E::GetCameraRotation();
    if (g_phase == Phase::Aim || g_phase == Phase::Wait) E::SetControlRotation(E::GetController(me), ue_wrap::FRotator{kSkyPitchDeg, cam.Yaw, 0.f});
    switch (g_phase) {
    case Phase::Aim:
        if (cam.Pitch < kSkyReachedDeg) return;
        g_phase = Phase::Swing;
        return;
    case Phase::Swing:
        if (!g_watched || !sg::NameWatchLive(kRowNotify, kTagNotify)) return;
        g_swingMs = coop::net::NowMs();
        g_phase = Phase::Wait;   // the notify watch reads from the swing on
        if (!coop::dev::bury_drill_dig::SwingShovel(me)) return Say(RV::Outcome::Invalid, "the second swing did not run");
        UE_LOGI("bury-drill: throw_measure: the client swings at the sky, its shovel loaded by the first dig");
        return;
    case Phase::Wait: {
        if (g_refused) {
            char why[120];
            std::snprintf(why, sizeof(why), "the host refused the throw, request %u, reason %u", g_requestId, static_cast<unsigned>(g_refusedReason));
            return Say(RV::Outcome::Invalid, why);
        }
        if (g_endSeen && !g_throwSeen) return Say(RV::Outcome::Invalid, "the swing ended and the game never called throwShovelItem on a loaded shovel");
        if (g_throwSeen && g_requestId == 0) return Say(RV::Outcome::Invalid, "the throw was taken and not asked of the host (the red, or a read that failed)");
        std::string host;
        if (g_throwSeen && PS::Peek(kRestMark, host)) SayMeasured(host);
        return;
    }
    default:
        return;
    }
}

void OnHoleBorn() {
    if (g_phase == Phase::Wait) ++g_holesAfter;
}

bool TickHost(uint64_t) {
    if (!g_hostHooked) {
        g_hostHooked = true;
        BTH::SetGrantHook(&OnGrant);
    }
    if (g_marked) return true;
    if (g_slot == 0 && !g_ball.Alive()) return false;
    void* const ball = g_ball.Get();
    if (!ball) {   // the ball ended (a clump that lands may turn into a pile): its last place is where it was seen
        MarkRest("ended (the actor is gone)");
        return true;
    }
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(ball, at)) return false;
    ++g_polls;
    g_last = at;
    const ue_wrap::FVector v = E::GetActorVelocity(ball);
    const double speed = std::sqrt(static_cast<double>(v.X) * v.X + static_cast<double>(v.Y) * v.Y + static_cast<double>(v.Z) * v.Z);
    UE_LOGI("bury-drill: throw_measure: host poll %d: ball at %.0f %.0f %.0f, %.0f cm/s", g_polls, static_cast<double>(at.X), static_cast<double>(at.Y),
            static_cast<double>(at.Z), speed);
    g_restPolls = speed < kRestCmPerS ? g_restPolls + 1 : 0;
    if (g_restPolls < kRestPolls) return false;
    MarkRest("at rest");
    return true;
}

void OnDisconnect() {
    g_phase = Phase::Start;
    g_swingMs = 0;
    g_notifyCount = 0;
    g_endSeen = g_throwSeen = g_refused = false;
    g_refusedReason = 0;
    g_requestId = 0;
    std::memset(g_place, 0, sizeof(g_place));
    std::memset(g_vel, 0, sizeof(g_vel));
    g_holesAfter = 0;
    g_ball.Reset();
    g_born = g_last = ue_wrap::FVector{};
    g_marked = false;
    g_restPolls = g_polls = 0;
    g_slot = 0;
}

}  // namespace coop::dev::bury_drill_throw
