// coop/creatures/piramid_sync.cpp -- see coop/creatures/piramid_sync.h. The pyramid-event
// choreography lane: client-mirror brain refusal at the script gate and the host-to-client gather
// relay. Everything else about the pyramid rides the generic rails: the world-actor pose mirror,
// the NPC lane for the wisps, the event replay verdict, the native event registry parity.

#include "coop/creatures/piramid_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/mirror_managers.h"  // WaMirrors() / NpcMirrors()
#include "coop/element/npc.h"
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace coop::piramid_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

constexpr const wchar_t* kPyramidClassName = L"piramid2_C";
constexpr const char*    kPyramidTypeName  = "piramid2_C";

// The brain's bodies, each reached only through a looping timer delegate (piramid2's BeginPlay binds them): seeWisps,
// randLoc and changeLook are the timers, checkIfReached the 1 Hz reached-check. Every walkTo call is inside seeWisps
// and randLoc, so refusing the four refuses every walk.
UE_FACT_FN(kRowSeeWisps, "piramid_sync", L"piramid2_C", L"seeWisps", Declared);
UE_FACT_FN(kRowCheckIfReached, "piramid_sync", L"piramid2_C", L"checkIfReached", Declared);
UE_FACT_FN(kRowRandLoc, "piramid_sync", L"piramid2_C", L"randLoc", Declared);
UE_FACT_FN(kRowChangeLook, "piramid_sync", L"piramid2_C", L"changeLook", Declared);

const ue_wrap::facts::Function* const kBrain[kBrainRowCount] = {
    &kRowSeeWisps, &kRowCheckIfReached, &kRowRandLoc, &kRowChangeLook,
};
constexpr size_t kRowReached = 1;          // kBrain's checkIfReached, the one body the gather replay runs
constexpr int kTagBrainBase = 0x50595200;  // 'PYR' + the row
constexpr int kTagReachedPost = 0x50595250;  // 'PYRP'

// The native reached-check commits at a 2D distance of 10000 or less. Both actors freeze at
// the host's commit (gathering latches, and the wisp's gather holds it), so the mirrors
// converge to the host's frozen distance, under the threshold by construction but often only
// just, since the 1 Hz check trips right under it. The pre-gate therefore sits above the
// native radius (it only avoids dispatching while the interpolation is still far out); the
// native re-check inside the replayed call is the real arbiter, and a branch-not-taken attempt
// is retried until the deadline. A pre-gate below the native radius starved the replay: the
// frozen distance landed between the two.
constexpr float kReplayAttemptRadius = 10500.0f;
// A gather relay that cannot converge (the mirror missing, the interpolation never closing) is
// dropped loudly after this window; the wisp's death still arrives through the NPC lane's
// destroy.
constexpr long long kReplayDeadlineMs = 5000;

std::atomic<coop::net::Session*> g_session{nullptr};
inline coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

bool g_watched[kBrainRowCount] = {};
bool g_reachedWatched = false;
bool g_saidLive = false;
bool g_warnedBirth = false;

// The class's members, read from the instance's class at first need and kept per class object (a world
// change that reloads the class asks again). A miss is said once per class object by the helper.
R::InstanceOffset g_wispTarget{L"wispTarget"};
R::BoolOffset     g_isWalking{L"isWalking"};
R::BoolOffset     g_gathering{L"gathering"};
// The facing axis: the pyramid's visible heading lives in the world rotation of its two arrow
// components (the actor root never yaws; the animation orients the body off the component).
// The host's turning step interpolates both components; the mirror's brain is refused, so
// nothing turns them and it would face its spawn heading forever.
R::InstanceOffset g_movementVector{L"movementVector"};
R::InstanceOffset g_arrow{L"Arrow"};
R::InstanceOffset g_relLook{L"relLook"};  // the head axis: the look-at's idle target vector

// This session's refusals by row. Game thread only: the gate fires its callbacks there.
unsigned long long g_refused[kBrainRowCount] = {};
bool g_said[kBrainRowCount] = {};
std::atomic<int> g_relayCount{0};

// The host gather edge detector: pyramid actor to its last-seen gathering flag (game thread
// only; the reached-check dispatch is timer-fired). Swept at 1 Hz against the live world-actor
// set, so a recycled heap address cannot inherit a stale true and eat a fresh pyramid's first
// relay.
std::unordered_map<void*, bool> g_lastGathering;
long long g_lastSweepMs = 0;

// The client's pending gather, a single slot: the host serialises gathers behind its own
// gathering latch, so a newer relay legitimately supersedes an unconverged older one.
struct PendingGather {
    uint32_t pyramidEid = 0;
    uint32_t wispEid = 0;
    long long deadlineMs = 0;
    bool active = false;
    float lastDist = -1.0f;  // last measured mirror 2D dist (deadline diagnostics)
    int attempts = 0;        // dispatch attempts (branch-not-taken retries)
};
PendingGather g_pending;

// The facing axis streams as the pose snapshot's auxiliary yaw, the host's true component
// heading at pose cadence. Deriving it from position deltas was refuted live: the native
// heading keeps easing toward the walk target for up to 10 s after motion stops, which no
// motion delta can observe.

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

// [dev] red arm of the pyramid drill, read once: the brain's watches never registered.
bool BrainGateOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::pyramid_brain_gate_off);
    return off;
}

bool OnClient() {
    auto* s = LoadSession();
    return s && s->running() && s->role() == coop::net::Role::Client;
}

// A bool member of `actor`'s class, false when the class declares none (said once by the helper).
bool ReadFlag(R::BoolOffset& member, void* actor) {
    int32_t off = -1;
    uint8_t mask = 0;
    return member.Of(actor, off, mask) && (*(reinterpret_cast<uint8_t*>(actor) + off) & mask) != 0;
}
void WriteFlag(R::BoolOffset& member, void* actor, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!member.Of(actor, off, mask)) return;
    uint8_t& b = *(reinterpret_cast<uint8_t*>(actor) + off);
    if (v) b |= mask; else b &= static_cast<uint8_t>(~mask);
}
// The wisp the pyramid is committed to, null when none or when the class declares no such member.
void* ReadWispTarget(void* actor) {
    const int32_t off = g_wispTarget.Of(actor);
    return off < 0 ? nullptr : *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(actor) + off);
}
void WriteWispTarget(void* actor, void* wisp) {
    const int32_t off = g_wispTarget.Of(actor);
    if (off >= 0) *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(actor) + off) = wisp;
}

// Brain refusal on client mirrors: the five bodies are refused at the gate, on every route. Any client-side
// pyramid is a mirror, since the client scheduler is dormant and the world-actor sync suppresses local
// allowlisted spawns, so a per-role test is the per-self test for this class. The gather replay's own
// dispatch of the reached-check passes, as a reflected call of ours.
sg::Verdict OnBrainPre(const sg::Call& c) {
    const size_t row = static_cast<size_t>(c.tag - kTagBrainBase);
    if (row >= kBrainRowCount) return sg::Verdict::Run;
    if (c.fromOurCode && row == kRowReached) return sg::Verdict::Run;
    if (!OnClient()) return sg::Verdict::Run;
    ++g_refused[row];
    if (!g_said[row]) {
        g_said[row] = true;
        UE_LOGI("piramid_sync: refused the pyramid's %ls on this client -- the host runs its brain (said once a "
                "session)", kBrain[row]->Name());
    }
    return sg::Verdict::Cancel;
}

// Host actor to lane identity: linear snapshots over the live elements, called once per gather and once per
// wisp-target change.
uint32_t FindWaEidForActor(void* actor) {
    std::vector<coop::element::WorldActor*> snap;
    coop::element::WaMirrors().Snapshot(snap);
    for (auto* el : snap)
        if (el && el->GetActor() == actor) return static_cast<uint32_t>(el->GetId());
    return 0;
}
uint32_t FindNpcEidForActor(void* actor) {
    std::vector<coop::element::Npc*> snap;
    coop::element::NpcMirrors().Snapshot(snap);
    for (auto* el : snap)
        if (el && el->GetActor() == actor) return static_cast<uint32_t>(el->GetId());
    return 0;
}

// The host gather detect: a POST observer on the reached-check (a 1 Hz timer dispatch, game
// thread). The gather commit is inside the function body (walking cleared, the wisp's gather,
// gathering set, the montage), so the POST reads the just-written flag and edge-detects its
// rise. The montage-completed path resets it off this seam; the next dispatch's POST records
// the falling edge (no relay) and re-arms the detector for the next wisp.
void OnReachedPost(const sg::Call& c) {
    void* const self = c.object;
    if (!self) return;
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    const bool gathering = ReadFlag(g_gathering, self);
    bool& last = g_lastGathering[self];
    if (gathering == last) return;
    last = gathering;
    if (!gathering) return;  // falling edge: gather finished -- nothing to relay
    void* wisp = ReadWispTarget(self);
    if (!wisp) {
        UE_LOGW("piramid-gather[host]: gathering rose with null wispTarget -- not relaying");
        return;
    }
    const uint32_t pyramidEid = FindWaEidForActor(self);
    const uint32_t wispEid = FindNpcEidForActor(wisp);
    if (pyramidEid == 0 || wispEid == 0) {
        UE_LOGW("piramid-gather[host]: identity unresolved (pyramidEid=%u wispEid=%u) -- not "
                "relaying (unmirrored wisp? WA element raced?)", pyramidEid, wispEid);
        return;
    }
    coop::net::PyramidGatherPayload p{};
    p.pyramidEid = pyramidEid;
    p.wispEid = wispEid;
    if (s->SendReliable(coop::net::ReliableKind::PyramidGather, &p, sizeof(p))) {
        g_relayCount.fetch_add(1, std::memory_order_relaxed);
        UE_LOGI("piramid-gather[host]: relayed gather pyramidEid=%u wispEid=%u", pyramidEid, wispEid);
    } else {
        UE_LOGW("piramid-gather[host]: SendReliable(PyramidGather) FAILED (pyramidEid=%u wispEid=%u)",
                pyramidEid, wispEid);
    }
}

void Register() {
    if (!BrainGateOff())
        for (size_t i = 0; i < kBrainRowCount; ++i)
            if (!g_watched[i])
                g_watched[i] = sg::WatchName(*kBrain[i], kTagBrainBase + static_cast<int>(i), &OnBrainPre, nullptr);
    if (!g_reachedWatched) g_reachedWatched = sg::WatchName(kRowCheckIfReached, kTagReachedPost, nullptr, &OnReachedPost);
}

bool BrainWatchesLive() {
    for (size_t i = 0; i < kBrainRowCount; ++i)
        if (!sg::NameWatchLive(*kBrain[i], kTagBrainBase + static_cast<int>(i))) return false;
    return true;
}

// Every watch this process asked for is live: the brain's five (not asked for under the drill's red arm) and
// the reached-check's observer.
bool WatchesLive() {
    return (BrainGateOff() || BrainWatchesLive()) && sg::NameWatchLive(kRowCheckIfReached, kTagReachedPost);
}

// Host, 1 Hz: drop edge-map entries whose actor is no longer a tracked pyramid (the event
// ended); a recycled address must not inherit a stale gathering flag.
void SweepStaleEdgeEntries() {
    if (g_lastGathering.empty()) return;
    std::vector<coop::element::WorldActor*> snap;
    coop::element::WaMirrors().Snapshot(snap);
    for (auto it = g_lastGathering.begin(); it != g_lastGathering.end();) {
        bool live = false;
        for (auto* el : snap)
            if (el && el->GetActor() == it->first) { live = true; break; }
        if (live) ++it; else it = g_lastGathering.erase(it);
    }
}

// Attempt the queued gather replay; retried every tick until converged or the deadline.
void TryReplayPendingGather() {
    if (!g_pending.active) return;
    if (NowMs() > g_pending.deadlineMs) {
        UE_LOGW("piramid-gather[client]: replay DEADLINE (pyramidEid=%u wispEid=%u lastDist=%.0f "
                "attempts=%d) -- dropped; wisp death still arrives via npc EntityDestroy",
                g_pending.pyramidEid, g_pending.wispEid, g_pending.lastDist, g_pending.attempts);
        g_pending.active = false;
        return;
    }
    coop::element::WorldActor* pel = coop::element::WaMirrors().Get(g_pending.pyramidEid);
    if (!pel || !pel->IsMirror()) return;
    void* pyr = pel->GetActor();
    if (!pyr || !R::IsLiveByIndex(pyr, pel->GetInternalIdx())) return;
    coop::element::Npc* wel = coop::element::NpcMirrors().Get(g_pending.wispEid);
    if (!wel) return;
    void* wisp = wel->GetActor();
    if (!wisp || !R::IsLiveByIndex(wisp, wel->GetInternalIdx())) return;
    if (g_wispTarget.Of(pyr) < 0 || ReadFlag(g_gathering, pyr)) {
        // Mid-gather already (a duplicate relay, or a prior replay landed): nothing to stage; or the class
        // declares no wispTarget, which the helper said, and nothing can be staged.
        g_pending.active = false;
        return;
    }
    ue_wrap::FVector pl{}, wl{};
    if (!E::TryGetActorLocation(pyr, pl) || !E::TryGetActorLocation(wisp, wl)) return;  // unread: wait a tick, as while converging
    const float dx = pl.X - wl.X, dy = pl.Y - wl.Y;
    g_pending.lastDist = std::sqrt(dx * dx + dy * dy);
    if (g_pending.lastDist > kReplayAttemptRadius) return;  // interp still converging
    // Stage the native inputs the host had at its own commit, then run the game's own branch. The
    // whole block is one inline game-thread sequence, so the tick cannot interleave: the staged
    // walking flag is only ever observed by the reached-check call below, which resets it in its
    // stop path before any tick could march on it.
    WriteWispTarget(pyr, wisp);
    WriteFlag(g_isWalking, pyr, true);
    bool called = false;
    {
        ue_wrap::ParamFrame frame(ue_wrap::facts::ResolveOn(kRowCheckIfReached, R::ClassOf(pyr)).Fn());
        if (frame.valid()) called = ue_wrap::Call(pyr, frame);  // a reflected call of ours: the gate's refusal lets it by
    }
    const bool gathering = ReadFlag(g_gathering, pyr);
    ++g_pending.attempts;
    if (!called || !gathering) {
        // Branch not taken (the distance read over the native radius inside the re-check, or the
        // frame failed): unstage, so the alive tick can never march on a stale latch, and retry
        // next tick; the mirrors are still converging toward the host's frozen truth.
        WriteFlag(g_isWalking, pyr, false);
        WriteWispTarget(pyr, nullptr);
        return;
    }
    // The suck is the wisp's own tick code: the wisp's gather, which the re-dispatched native
    // branch called on this mirror wisp, latches gathered and no movement and snapshots the mesh
    // start point; the rise itself is the wisp tick's gathered branch, which lerps the mesh toward
    // the pyramid's centre and shrinks it. The NPC mirror parks every non-swarm NPC tick off, so
    // without this the client wisp stays grounded and the pyramid's beams, tied to its centre,
    // stay long. Re-enabling the actor tick is safe: with gathered set the hunt AI is unreachable,
    // movement is off, and every reachable branch is a pure derivation of mirrored state, the same
    // principle as the pyramid mirror's own live tick. The wisp dies seconds later at the
    // montage's notify.
    E::SetActorTickEnabled(wisp, true);
    UE_LOGI("piramid-gather[client]: replay OK -- native gather running on mirror; wisp mirror "
            "tick ENABLED for the gathered rise (pyramidEid=%u wispEid=%u dist=%.0f attempts=%d)",
            g_pending.pyramidEid, g_pending.wispEid, g_pending.lastDist, g_pending.attempts);
    g_pending.active = false;
}

// The wisp-target eid cache: the resolve walks the NPC element table (a heap snapshot), fine
// on the rare gather but not at the pose stream's rate. The target changes on the 1 Hz
// seeWisps, gather and delete cadence, so a single pointer-to-eid memo collapses the per-tick
// cost to one pointer compare. Game thread only. One entry suffices: the event spawns one
// pyramid (two alternating pyramids would degrade to a per-tick resolve, not break).
void*    g_lastHostWisp = nullptr;
uint32_t g_lastHostWispEid = 0;

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    Register();
}

// What still polls, and why: the watches' own resolve (it runs on the game thread, so a tick drives it
// until the gate reports each one live, then never again), the host's 1 Hz sweep of the gather edge map, and the
// pending gather replay, whose
// readiness is two interpolated mirrors coming within the native radius of each other, a state nothing
// announces. The replay's first line is a flag test.
void Tick() {
    if (!g_saidLive) {
        Register();
        sg::ResolvePendingNames();
        if (WatchesLive()) {
            g_saidLive = true;
            UE_LOGI("piramid_sync: the pyramid's brain bodies and the reached-check's observer are watched -- a client "
                    "refuses the brain");
        }
    }
    auto* s = LoadSession();
    if (s && s->connected() && s->role() == coop::net::Role::Host) {
        const long long now = NowMs();
        if (now - g_lastSweepMs >= 1000) {
            g_lastSweepMs = now;
            SweepStaleEdgeEntries();
        }
        return;
    }
    TryReplayPendingGather();
}

// A mirror's BeginPlay has run (its timers are armed) by here. The first timer fires about a second on, so a
// watch live now has refused every body that ever ran; one not live is said once, and its bodies run.
void OnMirrorMaterialized(void* actor) {
    if (!actor || R::ClassNameOf(actor) != kPyramidClassName) return;
    if (!g_warnedBirth && !BrainWatchesLive()) {
        sg::ResolvePendingNames();
        if (!BrainWatchesLive()) {
            g_warnedBirth = true;
            UE_LOGW("piramid_sync: pyramid brain watch not live at a mirror's birth -- its brain runs");
        }
    }
    // The world-actor sync parks every mirror tick-off; the pyramid's tick carries the beam params, the
    // look-at and the hover smoothing, pure derivations of mirrored state (the march stays zero with its
    // walk refused).
    E::SetActorTickEnabled(actor, true);
    UE_LOGI("piramid_sync: pyramid mirror %p -- actor tick on (beam/look-at/hover drive live; brain refused)", actor);
}

bool ReadHostHeadingYaw(void* actor, float& outYaw) {
    // An offset miss: the caller falls back to the actor yaw. No live check here; the caller just
    // checked the actor.
    const int32_t off = g_movementVector.Of(actor);
    if (off < 0) return false;
    void* mv = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(actor) + off);
    if (!mv) return false;
    outYaw = E::GetComponentWorldRotation(mv).Yaw;
    return true;
}

void ApplyMirrorHeadingYaw(void* actor, float yaw) {
    const int32_t off = g_movementVector.Of(actor);
    if (off < 0) return;
    const ue_wrap::FRotator rot{0.f, yaw, 0.f};
    void* mv = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(actor) + off);
    if (mv) E::SetComponentWorldRotation(mv, rot);
    const int32_t arrowOff = g_arrow.Of(actor);
    if (arrowOff >= 0) {
        void* ar = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(actor) + arrowOff);
        if (ar) E::SetComponentWorldRotation(ar, rot);
    }
}

bool ReadHostRelLook(void* actor, float& outX, float& outY, float& outZ) {
    const int32_t off = g_relLook.Of(actor);
    if (off < 0) return false;
    const float* v = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(actor) + off);
    outX = v[0]; outY = v[1]; outZ = v[2];
    return true;
}

void ApplyMirrorRelLook(void* actor, float x, float y, float z) {
    const int32_t off = g_relLook.Of(actor);
    if (off < 0) return;
    // All zero means the host stream had no value (an offset miss on the host side): keep the
    // mirror's current target rather than yanking the head to the origin.
    if (x == 0.f && y == 0.f && z == 0.f) return;
    float* v = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(actor) + off);
    v[0] = x; v[1] = y; v[2] = z;
}

uint32_t ReadHostWispTargetEid(void* actor) {
    // During the walk-to-wisp phase the host's head eases toward the target's world location (the
    // tick's chase branch), while the mirror, its target nulled by design until the gather relay,
    // idled on a look wander the host itself was ignoring. So the target identity is streamed and
    // the mirror runs the same native branch. 0 means no target (an offset miss, or genuinely idle).
    if (!actor || g_wispTarget.Of(actor) < 0) return 0;
    void* wisp = ReadWispTarget(actor);
    if (!wisp) { g_lastHostWisp = nullptr; g_lastHostWispEid = 0; return 0; }
    if (wisp == g_lastHostWisp && g_lastHostWispEid != 0) return g_lastHostWispEid;
    const uint32_t eid = FindNpcEidForActor(wisp);  // once per target CHANGE (1 Hz seeWisps cadence)
    g_lastHostWisp = wisp;
    g_lastHostWispEid = eid;
    return eid;
}

void ApplyMirrorWispTarget(void* actor, uint32_t wispEid) {
    if (!actor || g_wispTarget.Of(actor) < 0) return;
    // While the mirror is mid-gather the field belongs to the gather choreography (the replay
    // staged it; the montage's notify consumes and clears it natively). The host clears its own
    // target on its own montage clock, and pushing that clear here mid-suck would strand the
    // mirror's delete path. Hands off until the mirror's gathering falls.
    if (ReadFlag(g_gathering, actor)) return;
    if (wispEid == 0) {
        if (ReadWispTarget(actor)) {
            WriteWispTarget(actor, nullptr);
            UE_LOGI("piramid-brain[client]: mirror wispTarget CLEARED (host idle)");
        }
        return;
    }
    coop::element::Npc* wel = coop::element::NpcMirrors().Get(wispEid);
    if (!wel) return;  // wisp mirror not materialized yet -- the next batch retries naturally
    void* wisp = wel->GetActor();
    if (!wisp || !R::IsLiveByIndex(wisp, wel->GetInternalIdx())) return;
    if (ReadWispTarget(actor) != wisp) {
        WriteWispTarget(actor, wisp);
        UE_LOGI("piramid-brain[client]: mirror wispTarget -> npc eid=%u (native chase branch "
                "steers head/searchlight during the walk)", wispEid);
    }
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    // Read the current truth off the live actors: a pyramid whose gathering flag is latched right now
    // is mid-choreography, so the commit is re-sent to this joiner and its mirror replays it (the
    // original relay fired before this peer connected). The wisp may already be consumed (the NPC
    // lane retired it); then the joiner only misses the beam tail, and there is nothing valid to
    // stage, so skip. A join snapshot of a latched flag, not a poll.
    std::vector<coop::element::WorldActor*> snap;
    coop::element::WaMirrors().Snapshot(snap);
    for (auto* el : snap) {
        if (!el || el->GetTypeName() != kPyramidTypeName) continue;
        void* pyr = el->GetActor();
        if (!pyr || !R::IsLiveByIndex(pyr, el->GetInternalIdx())) continue;
        if (!ReadFlag(g_gathering, pyr)) continue;
        void* wisp = ReadWispTarget(pyr);
        const uint32_t wispEid = wisp ? FindNpcEidForActor(wisp) : 0;  // ptr compare only -- no deref
        if (wispEid == 0) {
            UE_LOGI("piramid-gather[host]: join-edge slot=%d -- gather in flight but the wisp is "
                    "already retired; not re-sending (joiner misses only the beam tail)", slot);
            continue;
        }
        coop::net::PyramidGatherPayload p{};
        p.pyramidEid = static_cast<uint32_t>(el->GetId());
        p.wispEid = wispEid;
        if (s->SendReliableToSlot(slot, coop::net::ReliableKind::PyramidGather, &p, sizeof(p))) {
            UE_LOGI("piramid-gather[host]: join-edge slot=%d re-sent in-flight gather "
                    "pyramidEid=%u wispEid=%u", slot, p.pyramidEid, p.wispEid);
        } else {
            UE_LOGW("piramid-gather[host]: join-edge slot=%d PyramidGather re-send FAILED "
                    "(pyramidEid=%u wispEid=%u)", slot, p.pyramidEid, p.wispEid);
        }
    }
}

void OnDisconnect() {
    unsigned long long total = 0;
    for (size_t i = 0; i < kBrainRowCount; ++i) total += g_refused[i];
    if (total)
        UE_LOGI("piramid_sync: session end -- %llu brain bodies refused on this client", total);
    for (size_t i = 0; i < kBrainRowCount; ++i) { g_refused[i] = 0; g_said[i] = false; }
    g_pending = PendingGather{};
    // The host target memo: a recycled actor address in a new session must not alias the old
    // session's eid.
    g_lastHostWisp = nullptr;
    g_lastHostWispEid = 0;
    // The probe counters are per session: a forced re-run in the same process after a reconnect
    // must not see the previous session's relays.
    g_relayCount.store(0, std::memory_order_relaxed);
    g_lastGathering.clear();
    // The watches stay for the process: role- and session-gated inside, as the NPC and world-actor
    // observers are.
}

void OnPyramidGather(const coop::net::PyramidGatherPayload& payload) {
    if (!LoadSession()) return;
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(payload.pyramidEid) ||
        !coop::element::Registry::IsAllowedHostAllocatedEid(payload.wispEid)) {
        UE_LOGW("piramid-gather[client]: eid out of host range (pyramid=%u wisp=%u) -- dropping",
                payload.pyramidEid, payload.wispEid);
        return;
    }
    g_pending.pyramidEid = payload.pyramidEid;
    g_pending.wispEid = payload.wispEid;
    g_pending.deadlineMs = NowMs() + kReplayDeadlineMs;
    g_pending.lastDist = -1.0f;
    g_pending.attempts = 0;
    g_pending.active = true;
    UE_LOGI("piramid-gather[client]: queued replay pyramidEid=%u wispEid=%u (deadline %lld ms)",
            payload.pyramidEid, payload.wispEid, kReplayDeadlineMs);
}

bool DebugHooksArmed() { return g_saidLive; }
int  DebugHostRelayCount() { return g_relayCount.load(std::memory_order_relaxed); }

}  // namespace coop::piramid_sync
