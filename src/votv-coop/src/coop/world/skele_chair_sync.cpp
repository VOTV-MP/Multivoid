// coop/world/skele_chair_sync.cpp -- see coop/world/skele_chair_sync.h.
//
// 0.9.0n. triggerBase_skeleChair_C::runTrigger(owner, index): out in game mode 6; the seat is getObjectFromKey
// (centerChair) as a prop_seat_C, else GetActorOfClass(prop_seat_C); with one, K2_SetActorRotation(the trigger's
// rotation), setPropProps(false, false, false, true) and a skeletonChair_C spawned at the trigger's transform; without
// one, a hint. skeletonChair_C derives from Actor alone. The box trigger_box_N_skeleChair has n 1 and no filter.

#include "coop/world/skele_chair_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::skele_chair_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

UE_FACT_FN(kRowRun, "skele_chair_sync", L"triggerBase_skeleChair_C", L"runTrigger", Declared);
constexpr int kTag = 0x534B4348;   // 'SKCH'
constexpr float kSatCm = 200.f;    // a skeleton this near the trigger already sits there
constexpr uint64_t kWaitMs = 20000;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchedTried = false;
bool g_replaying = false;          // CLIENT: the run is the cue's own
bool g_owed = false;               // CLIENT: a cue whose trigger was not here yet
uint64_t g_owedUntil = 0;
uint32_t g_sent = 0, g_ran = 0, g_refused = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}
bool IsHost() { N::Session* s = Running(); return s && s->role() == N::Role::Host; }
bool IsClient() { N::Session* s = Running(); return s && s->role() == N::Role::Client; }

void* One(const wchar_t* cls) {
    void* one[1];
    return ue_wrap::world_instances::Find(cls, one, 1) > 0 && one[0] && R::IsLive(one[0]) ? one[0] : nullptr;
}

void* Trigger() { return One(L"triggerBase_skeleChair_C"); }

// A skeleton already sits at the trigger.
bool Seated(void* trigger) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(trigger, at)) return false;
    void* found[8];
    const int n = ue_wrap::world_instances::Find(L"skeletonChair_C", found, 8);
    for (int i = 0; i < n; ++i) {
        ue_wrap::FVector s{};
        if (!found[i] || !R::IsLive(found[i]) || !E::TryGetActorLocation(found[i], s)) continue;
        const float dx = s.X - at.X, dy = s.Y - at.Y, dz = s.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz <= kSatCm * kSatCm) return true;
    }
    return false;
}

void Send(N::Session& s, void* trigger, int slot) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(trigger, at)) return;
    N::EventCuePayload p{};
    p.cueId = kCueSkeleChair;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
}

// CLIENT: the box here runs for whoever touched it on this machine; the host's run is the one.
sg::Verdict OnRunPre(const sg::Call& c) {
    if (c.tag != kTag || !IsClient() || g_replaying) return sg::Verdict::Run;
    if (++g_refused <= 2) UE_LOGI("skele_chair: this client's own skeleton chair run refused -- the host's runs");
    return sg::Verdict::Cancel;
}

void OnRunPost(const sg::Call& c) {
    N::Session* const s = Running();
    if (c.tag != kTag || !s || s->role() != N::Role::Host || !s->connected() || !c.object) return;
    Send(*s, c.object, -1);
    UE_LOGI("skele_chair: the host's skeleton chair ran -- sent to every client");
}

// CLIENT: run this world's trigger once, as the host's ran. False while it is not here.
bool RunHere() {
    void* const trigger = Trigger();
    if (!trigger) return false;
    if (Seated(trigger)) return true;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(trigger), L"runTrigger"));
    g_replaying = true;
    const bool ran = f.valid() && f.Set<void*>(L"owner", nullptr) && f.Set<int32_t>(L"index", 0) && ue_wrap::Call(trigger, f);
    g_replaying = false;
    ++g_ran;
    UE_LOGI("skele_chair: the host's skeleton chair run here (ran=%d, seated=%d)", ran ? 1 : 0, Seated(trigger) ? 1 : 0);
    return true;
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchedTried) return;
    g_watchedTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowRun, kTag, &OnRunPre, &OnRunPost))
        UE_LOGI("skele_chair: the skeleton chair trigger is watched");
    else
        UE_LOGE("skele_chair_sync: the watch on %ls::%ls was refused", (kRowRun).Class(), (kRowRun).Name());
}

void Tick() {
    if (!Running()) return;
    if (!g_owed || !IsClient()) return;
    if (RunHere() || ::GetTickCount64() > g_owedUntil) g_owed = false;
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueSkeleChair) return false;
    if (!IsClient() || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    if (!RunHere()) {
        g_owed = true;
        g_owedUntil = ::GetTickCount64() + kWaitMs;
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running();
    void* const trigger = Trigger();
    if (!s || s->role() != N::Role::Host || !trigger || !Seated(trigger)) return;
    Send(*s, trigger, slot);
    UE_LOGI("skele_chair: slot %d's world is ready -- the skeleton in the chair sent to it", slot);
}

void OnDisconnect() {
    if (g_sent || g_ran || g_refused)
        UE_LOGI("skele_chair: session end -- sent %u, run here %u, own runs refused %u", g_sent, g_ran, g_refused);
    g_sent = g_ran = g_refused = 0;
    g_owed = g_replaying = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::skele_chair_sync
