// coop/dev/ragdoll_body_drill_cost.cpp -- the ragdoll drill's cost arm (see coop/dev/ragdoll_body_drill.h): what fifteen fallen peers cost a
// viewer in frame time, the measure the build sheet's section 5 owes (falling at most +2 ms, resting at most +0.5 ms).
// The HOST measures alone; its client only idles. After a stand on the landscape the frame rate is uncapped (t.MaxFPS 0, r.VSync 0) and
// the frame time is read as the gap between presented frames (frame_gaps): a baseline of 10 s with no bodies, then 14 spare puppets are
// spawned 1.5 m above the floor in a row along the view, 3 m apart, and each is risen through the product's own PeerRagdoll (the
// OnWireBit edge and the first SetPose packet run RiseBody and RunBodySteps). The puppets themselves (render, tick) cost frame time that
// is no ragdoll's, so a STANDING window of 10 s, the puppets spawned and not risen, is the control: the bounds apply to falling minus
// standing and resting minus standing, and standing minus baseline is reported. The falling window is the 3 s after the rises' own
// frames; the resting window 10 s once every body sleeps, or 20 s after the rises at the latest. The puppets are destroyed and the
// console variables given back before the verdict. The follow's per-packet pull is not part of it: after the rise no packet is fed.

#include "ragdoll_body_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/frame_gaps.h"
#include "coop/player/local_body.h"
#include "coop/player/peer_ragdoll.h"

#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_bones.h"
#include "ue_wrap/engine/engine_cvar.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_skel_physics.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <vector>

namespace coop::dev::ragdoll_body_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace Pup = ue_wrap::puppet;
namespace FG = coop::dev::frame_gaps;
using ue_wrap::FVector;

constexpr int kBodies = 14;
constexpr float kFirstCm = 400.f, kSpacingCm = 300.f, kLiftCm = 150.f, kLandedCm = 100.f;
constexpr uint64_t kReadyBoundMs = 300000, kStepBoundMs = 60000;
constexpr uint64_t kBaselineMs = 10000, kStandMs = 10000, kFallMs = 3000, kRestWinMs = 10000, kRestWaitMs = 20000, kPollMs = 250;
constexpr uint64_t kWarmFrames = 60, kMinFrames = 30, kRiseSettleFrames = 3;
constexpr double kFallBoundMs = 2.0, kRestBoundMs = 0.5;
constexpr uint8_t kNoSlot = 255;  // no registered peer: the seat owner's release finds nothing to let go

enum class Step { Ready, Land, Uncap, Warm, Baseline, Spawn, StandSettle, Standing, Rise, Settle, Fall, RestWait, RestWin, Done };

struct Stats {
    size_t n = 0;
    double mean = 0, median = 0, p95 = 0, inBand = 0;  // inBand: the share of frames 15 to 18.5 ms long, a 60 Hz frame
};
struct Window {
    uint64_t s0 = 0, t0 = 0;  // the frame serial and the clock at its start
};

Step g_step = Step::Ready;
uint64_t g_startMs = 0, g_stepMs = 0, g_riseMs = 0, g_pollMs = 0, g_serial0 = 0, g_riseSerial = 0, g_spawnSerial = 0;
bool g_landTried = false, g_uncapped = false, g_cvarsRead = false;
float g_origFps = 0.f, g_origVsync = 0.f, g_yaw = 0.f, g_half = 0.f;
double g_riseTickMs = 0;
int g_spawned = 0, g_asleepStart = 0, g_asleepEnd = 0;
FVector g_landAt{}, g_stand{};
Window g_win;
Stats g_base, g_standing, g_fall, g_rest;
ue_wrap::CachedObjRef g_actor[kBodies];
coop::PeerRagdoll g_rag[kBodies];

void Next(Step s, uint64_t now) {
    g_step = s;
    g_stepMs = now;
}

// The frames of [s0, s1) summarised; false when fewer than kMinFrames (or none: the ring wrapped) were read.
bool Collect(uint64_t s0, uint64_t s1, Stats& out) {
    std::vector<float> g;
    if (!FG::Read(s0, s1, g) || g.size() < kMinFrames) {
        Invalid("cost: a window held %zu presented frames of the %llu it needs", g.size(), static_cast<unsigned long long>(kMinFrames));
        return false;
    }
    double sum = 0;
    size_t band = 0;
    for (const float v : g) {
        sum += static_cast<double>(v);
        if (v >= 15.f && v <= 18.5f) ++band;
    }
    out.n = g.size();
    out.mean = sum / static_cast<double>(out.n);
    out.inBand = static_cast<double>(band) / static_cast<double>(out.n);
    const auto at = [&g](double q) {
        const size_t k = static_cast<size_t>(q * static_cast<double>(g.size() - 1) + 0.5);
        std::nth_element(g.begin(), g.begin() + static_cast<std::ptrdiff_t>(k), g.end());
        return static_cast<double>(g[k]);
    };
    out.median = at(0.5);
    out.p95 = at(0.95);
    return true;
}

bool SpawnOne(int i) {
    void* const local = Local();
    if (!local) return false;
    const float rad = g_yaw * 0.01745329252f;
    const float dist = kFirstCm + kSpacingCm * static_cast<float>(i);
    const float x = g_stand.X + std::cos(rad) * dist, y = g_stand.Y + std::sin(rad) * dist;
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitStatDyn(local, {x, y, g_stand.Z + 300.f}, {x, y, g_stand.Z - 1500.f}, &hit) || !hit.blocked) {
        Invalid("cost: no floor under body %d at (%.0f,%.0f)", i, static_cast<double>(x), static_cast<double>(y));
        return false;
    }
    // The skin and the AnimClass the product's puppet takes (RemotePlayer::Spawn); the spawn is the skin preview's: a puppet that is no peer's.
    void* skin = coop::local_body::NativeBodyMesh();
    if (!skin) skin = Pup::GetMeshPlayerVisibleAsset(local);
    void* const actor = Pup::SpawnPuppet({x, y, hit.point.Z + g_half + kLiftCm}, skin, Pup::GetMeshPlayerVisibleAnimClass(local));
    if (!actor) {
        Invalid("cost: the puppet %d did not spawn", i);
        return false;
    }
    g_actor[i].Set(actor);
    ++g_spawned;
    return true;
}

int CountAsleep() {
    int asleep = 0;
    for (int i = 0; i < kBodies; ++i) {
        void* const mesh = g_rag[i].OwnMesh();
        bool awake = true;
        if (mesh && E::ReadAnyBodyAwake(mesh, awake) && !awake) ++asleep;
    }
    return asleep;
}

// Every spawned puppet destroyed, the frame clock stopped, the console variables given back. False when they could not be.
bool Cleanup() {
    for (int i = 0; i < kBodies; ++i) {
        if (void* const actor = g_actor[i].Get()) {
            g_rag[i].TeardownForDestroy();
            E::DestroyActor(actor);
        }
        g_actor[i].Reset();
    }
    g_spawned = 0;
    // Every session's end comes here, and the frame clock is every drill's: only the uncap starts it for this one.
    if (!g_uncapped) return true;
    FG::Stop();
    g_uncapped = false;
    if (!g_cvarsRead) {
        Fact("the console variables were not read before the uncap: t.MaxFPS and r.VSync stay as the uncap left them");
        return false;
    }
    wchar_t cmd[64];
    std::swprintf(cmd, 64, L"t.MaxFPS %g", static_cast<double>(g_origFps));
    const bool fps = E::ExecuteConsoleCommand(cmd);
    std::swprintf(cmd, 64, L"r.VSync %d", static_cast<int>(std::lround(g_origVsync)));
    return E::ExecuteConsoleCommand(cmd) && fps;
}

void Finish() {
    // The control is the standing puppets, not the empty baseline: the puppets' own render and tick are not a ragdoll's cost.
    const double puppetD = g_standing.mean - g_base.mean, fallD = g_fall.mean - g_standing.mean, restD = g_rest.mean - g_standing.mean;
    Fact("frame gaps in ms: baseline mean %.2f median %.2f p95 %.2f (%zu frames); standing mean %.2f median %.2f p95 %.2f (%zu); falling "
         "mean %.2f median %.2f p95 %.2f (%zu); resting mean %.2f median %.2f p95 %.2f (%zu); asleep %d at the resting window's start and "
         "%d at its end; the %d rises took %.1f ms in one tick",
         g_base.mean, g_base.median, g_base.p95, g_base.n, g_standing.mean, g_standing.median, g_standing.p95, g_standing.n, g_fall.mean,
         g_fall.median, g_fall.p95, g_fall.n, g_rest.mean, g_rest.median, g_rest.p95, g_rest.n, g_asleepStart, g_asleepEnd, kBodies,
         g_riseTickMs);
    const bool restored = Cleanup();
    g_step = Step::Done;
    char msg[400];
    std::snprintf(msg, sizeof(msg),
                  "cost: falling minus standing %+.2f ms (bound %g), resting minus standing %+.2f ms (bound %g); the %d puppets' own cost "
                  "(standing minus baseline) %+.2f ms, reported; baseline %.2f ms, standing %.2f ms; bodies asleep %d of %d%s",
                  fallD, kFallBoundMs, restD, kRestBoundMs, kBodies, puppetD, g_base.mean, g_standing.mean, g_asleepEnd, kBodies,
                  restored ? "" : "; the console variables were not given back");
    if (fallD > kFallBoundMs || restD > kRestBoundMs) Fail("%s", msg);
    else Pass("%s", msg);
}

}  // namespace

void CostTick() {
    if (!IsHost() || g_step == Step::Done) return;
    const uint64_t now = NowMs();
    if (g_startMs == 0) g_startMs = now;
    const bool bounded = g_step == Step::Land || g_step == Step::Warm || g_step == Step::StandSettle || g_step == Step::Settle;
    if (bounded && now - g_stepMs > kStepBoundMs) {
        Invalid("cost: a step did not complete in %llu ms (step %d)", static_cast<unsigned long long>(kStepBoundMs), static_cast<int>(g_step));
        return;
    }
    switch (g_step) {
    case Step::Ready: {
        if (!Ready()) {
            if (now - g_startMs > kReadyBoundMs) Invalid("cost: the host and its client were never both ready");
            return;
        }
        if (!CheckAsset()) return;
        if (coop::config::ResolveFlag(::coop::config_registry::rows::world_ragdoll_plush)) {
            Invalid("cost: world.ragdoll_plush is on; the arm measures the body display");
            return;
        }
        Fact("ready: the world is up, the asset is prepared, the display is the body");
        Next(Step::Land, now);
        return;
    }
    case Step::Land: {
        void* const local = Local();
        if (!local) return;
        if (!g_landTried) {
            g_landTried = true;
            if (!LandOnLandscape(local, &g_landAt)) {
                Invalid("cost: no stand on the landscape was found");
                return;
            }
            Fact("placed on the landscape at (%.0f,%.0f,%.0f)", static_cast<double>(g_landAt.X), static_cast<double>(g_landAt.Y),
                 static_cast<double>(g_landAt.Z));
        }
        FVector at{};
        if (!E::TryGetActorLocation(local, at) || std::hypot(at.X - g_landAt.X, at.Y - g_landAt.Y) >= kLandedCm) return;
        void* const ctrl = E::GetController(local);
        if (!ctrl) {
            Invalid("cost: the local player has no controller to read the view from");
            return;
        }
        g_yaw = E::GetControlRotation(ctrl).Yaw;
        g_half = E::GetActorCharacterHalfHeight(local);
        g_stand = at;
        Next(Step::Uncap, now);
        return;
    }
    case Step::Uncap: {
        g_cvarsRead = E::ReadConsoleVariableFloat(L"t.MaxFPS", g_origFps) && E::ReadConsoleVariableFloat(L"r.VSync", g_origVsync);
        g_uncapped = true;  // before the calls: the cleanup gives back whatever was tried
        if (!E::ExecuteConsoleCommand(L"r.VSync 0") || !E::ExecuteConsoleCommand(L"t.MaxFPS 0")) {
            Invalid("cost: the console did not take the uncap");
            return;
        }
        FG::Start();
        g_serial0 = FG::Serial();
        Fact("uncapped (t.MaxFPS was %s%.0f, r.VSync %s%.0f); the frame clock runs", g_cvarsRead ? "" : "unread ", static_cast<double>(g_origFps),
             g_cvarsRead ? "" : "unread ", static_cast<double>(g_origVsync));
        Next(Step::Warm, now);
        return;
    }
    case Step::Warm:
        if (FG::Serial() < g_serial0 + kWarmFrames) return;  // frames after the uncap, counted: the cap lifts at the next frame
        g_win = {FG::Serial(), now};
        Next(Step::Baseline, now);
        return;
    case Step::Baseline: {
        if (now - g_win.t0 < kBaselineMs) return;
        if (!Collect(g_win.s0, FG::Serial(), g_base)) return;
        // A frame that is 60 Hz and 16 ms or longer is the cap's own, not a workload: the uncap did not take.
        if (g_base.mean >= 16.0 && g_base.inBand >= 0.8) {
            Invalid("cost: the frame rate stayed capped: baseline mean %.2f ms with %.0f%% of its frames 15 to 18.5 ms long", g_base.mean,
                    g_base.inBand * 100.0);
            return;
        }
        Fact("baseline: mean %.2f ms, median %.2f, p95 %.2f over %zu frames", g_base.mean, g_base.median, g_base.p95, g_base.n);
        Next(Step::Spawn, now);
        return;
    }
    case Step::Spawn:
        if (g_spawned < kBodies) {
            SpawnOne(g_spawned);  // one a tick: a spawn is not part of any window
            return;
        }
        g_spawnSerial = FG::Serial();
        Next(Step::StandSettle, now);
        return;
    case Step::StandSettle:
        if (FG::Serial() < g_spawnSerial + kRiseSettleFrames) return;  // the frames that held the last spawn are not the standing cost
        g_win = {FG::Serial(), now};
        Next(Step::Standing, now);
        return;
    case Step::Standing: {
        if (now - g_win.t0 < kStandMs) return;
        if (!Collect(g_win.s0, FG::Serial(), g_standing)) return;
        Fact("standing: mean %.2f ms, median %.2f, p95 %.2f over %zu frames (%+.2f ms from the baseline: the puppets' own cost)",
             g_standing.mean, g_standing.median, g_standing.p95, g_standing.n, g_standing.mean - g_base.mean);
        Next(Step::Rise, now);
        return;
    }
    case Step::Rise: {
        const auto t0 = std::chrono::steady_clock::now();
        int risen = 0;
        for (int i = 0; i < kBodies; ++i) {
            void* const actor = g_actor[i].Get();
            void* const mesh = actor ? Pup::GetNativeBodyMeshComponent(actor) : nullptr;
            FVector pelvis{};
            if (!mesh || !E::GetBoneWorldLocationByName(mesh, L"pelvis", pelvis)) continue;
            // The streamed pelvis is the body's own: the rise places nothing and the follow has nothing to correct.
            coop::net::RagdollPoseSnapshot snap{};
            snap.x = pelvis.X;
            snap.y = pelvis.Y;
            snap.z = pelvis.Z;
            const int32_t idx = R::InternalIndexOf(actor);
            g_rag[i].OnWireBit(true, actor, idx, kNoSlot);
            if (g_rag[i].SetPose(snap, actor, idx, kNoSlot) == coop::PeerRagdoll::PoseResult::Shown && g_rag[i].OwnMesh()) ++risen;
        }
        g_riseTickMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (risen != kBodies) {
            Invalid("cost: only %d of %d bodies rose (the PeerRagdoll lines say why)", risen, kBodies);
            return;
        }
        g_riseMs = now;
        g_riseSerial = FG::Serial();
        Next(Step::Settle, now);
        return;
    }
    case Step::Settle:
        if (FG::Serial() < g_riseSerial + kRiseSettleFrames) return;  // the frames that held the rises' own calls are not the fall's
        g_win = {FG::Serial(), now};
        Next(Step::Fall, now);
        return;
    case Step::Fall: {
        if (now - g_win.t0 < kFallMs) return;
        if (!Collect(g_win.s0, FG::Serial(), g_fall)) return;
        Fact("falling: mean %.2f ms, median %.2f, p95 %.2f over %zu frames", g_fall.mean, g_fall.median, g_fall.p95, g_fall.n);
        g_pollMs = 0;
        Next(Step::RestWait, now);
        return;
    }
    case Step::RestWait: {
        const bool bound = now - g_riseMs >= kRestWaitMs;
        if (now - g_pollMs < kPollMs && !bound) return;
        g_pollMs = now;
        const int asleep = CountAsleep();
        if (asleep < kBodies && !bound) return;
        g_asleepStart = asleep;
        g_win = {FG::Serial(), now};
        Fact("resting window opens: %d of %d bodies asleep, %llu ms after the rises", asleep, kBodies,
             static_cast<unsigned long long>(now - g_riseMs));
        Next(Step::RestWin, now);
        return;
    }
    case Step::RestWin: {
        if (now - g_win.t0 < kRestWinMs) return;
        if (!Collect(g_win.s0, FG::Serial(), g_rest)) return;
        g_asleepEnd = CountAsleep();
        Finish();
        return;
    }
    case Step::Done: return;
    }
}

void CostReset() {
    Cleanup();
    g_step = Step::Ready;
    g_startMs = g_stepMs = g_riseMs = g_pollMs = g_serial0 = g_riseSerial = g_spawnSerial = 0;
    g_landTried = g_cvarsRead = false;
    g_riseTickMs = 0;
    g_asleepStart = g_asleepEnd = 0;
    g_win = Window{};
    g_base = g_standing = g_fall = g_rest = Stats{};
}

}  // namespace coop::dev::ragdoll_body_drill::detail
