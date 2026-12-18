// coop/creatures/piramid_sync.cpp -- see coop/creatures/piramid_sync.h. The pyramid-event
// choreography lane: client-mirror brain refusal at the script gate and the host-to-client gather
// relay. Everything else about the pyramid rides the generic rails: the world-actor pose mirror,
// the NPC lane for the wisps, the event replay verdict, the native event registry parity.

#include "coop/creatures/piramid_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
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
#include "ue_wrap/core/script_fingerprint.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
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
// The wisp's half of the gather: the pyramid's reached-check calls it on the wisp it commits to, and only that.
UE_FACT_FN(kRowGather, "piramid_sync", L"killerwisp_C", L"gather", Declared);
// The pyramid's own event graph, entered at the gather's commit. The graph's fingerprint writes code offsets as labels, so a
// build that re-lays the graph out keeps its hash: the entry's own bytes are checked before the first entry (EntryStands).
UE_FACT_FN(kRowGraph, "piramid_sync", L"piramid2_C", L"ExecuteUbergraph_piramid2", Declared);

const ue_wrap::facts::Function* const kBrain[kBrainRowCount] = {
    &kRowSeeWisps, &kRowCheckIfReached, &kRowRandLoc, &kRowChangeLook,
};
constexpr int kTagBrainBase = 0x50595200;  // 'PYR' + the row
constexpr int kTagGather    = 0x50595247;  // 'PYRG'

// The gather's commit in the graph: `let this.isWalking = false`, the first statement of checkIfReached's reached branch
// (piramid2.offsets.txt:527). From there the bytecode runs moveAnim(false), wispTarget.gather, gathering = true, the montage
// proxy and Timeline_2. It sits past the reached-check's distance test, so the host's verdict is applied with no wait on the
// mirrors' distance. The statement is 11 bytes in memory (EX_LetBool 0x14, EX_InstanceVariable 0x01 + the isWalking property's
// pointer, EX_False 0x28); a build that moves it fails that check and applies nothing.
constexpr int32_t kEntryGatherCommit = 6733;

// The held gather's kind in bind_wait: a gather whose mirror is not bound yet waits for it.
constexpr uint16_t kGatherKind = static_cast<uint16_t>(coop::net::ReliableKind::PyramidGather);

std::atomic<coop::net::Session*> g_session{nullptr};
inline coop::net::Session* LoadSession() { return g_session.load(std::memory_order_acquire); }

bool g_watched[kBrainRowCount] = {};
bool g_gatherWatched = false;
bool g_saidLive = false;
bool g_warnedBirth = false;

// The class's members, read from the instance's class at first need and kept per class object: a member of one
// class never changes, so a hit and a miss both hold for that class (the shared helper says a miss once).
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
// The wisp's gather frame: the pyramid it is gathered to.
R::ParamOffset    g_piram2Param{L"piram2"};
R::BoolOffset     g_wispGathered{L"gathered"};  // killerwisp_C's latch, set by its gather

// This session's refusals by row and what the pyramid drill reads. Game thread only: the gate fires
// its callbacks there.
unsigned long long g_refused[kBrainRowCount] = {};
bool g_said[kBrainRowCount] = {};
int g_gatherSeen = 0;
int g_relayed = 0;
int g_arrived = 0;
bool g_saidRelayOff = false;
bool g_saidCommitOff = false;
bool g_saidNotTaken = false;

// Whether the graph's bytes at the entry are the commit's first statement, asked once per graph function and kept; a miss is
// said once for the process.
void* g_entryFn = nullptr;
bool  g_entryStands = false;
bool  g_saidEntryBad = false;

// The facts of the gather's one application on this client, and the pyramid it ran on, which is held by its eid and never as a
// pointer. g_heldEid is the eid a gather waits on in bind_wait, 0 when none.
EntryReads g_entry{};
uint32_t   g_entryPyramidEid = 0;
uint32_t   g_heldEid = 0;

// The facing axis streams as the pose snapshot's auxiliary yaw, the host's true component
// heading at pose cadence. Deriving it from position deltas was refuted live: the native
// heading keeps easing toward the walk target for up to 10 s after motion stops, which no
// motion delta can observe.

// [dev] red arms of the pyramid drill, each read once: the brain's watches never registered, the gather
// watch relaying nothing, and the client's receive that never applies the commit.
bool BrainGateOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::pyramid_brain_gate_off);
    return off;
}
bool RelayOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::pyramid_gather_relay_off);
    return off;
}
bool CommitOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::pyramid_gather_commit_off);
    return off;
}

bool OnClient() {
    auto* s = LoadSession();
    return s && s->running() && s->role() == coop::net::Role::Client;
}

// A bool member of `actor`'s class, false when the class declares none (said once).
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

// Brain refusal on client mirrors: the four bodies are refused at the gate, on every route. Any client-side
// pyramid is a mirror, since the client scheduler is dormant and the world-actor sync suppresses local
// allowlisted spawns, so a per-role test is the per-self test for this class. No body is let by: the
// gather's commit enters the graph past the reached-check, so a client cancels all four with no exception.
sg::Verdict OnBrainPre(const sg::Call& c) {
    const size_t row = static_cast<size_t>(c.tag - kTagBrainBase);
    if (row >= kBrainRowCount) return sg::Verdict::Run;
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

// The host gather: the wisp's own gather, which the pyramid's reached-check calls at its commit (the one caller of
// the wisp's gather; the pyramid is its `piram2` argument and the wisp the instance), so the POST names both
// identities with no read of the pyramid's target and no edge to detect. The montage-completed path
// resets the pyramid's flag off this seam, and the next wisp's gather is the next call.
void OnGatherPost(const sg::Call& c) {
    auto* s = LoadSession();
    if (!s || !s->connected() || s->role() != coop::net::Role::Host || !c.object || !c.locals) return;
    ++g_gatherSeen;
    const int32_t off = g_piram2Param.Of(c.function);
    void* const pyramid = off >= 0 ? *reinterpret_cast<void**>(c.locals + off) : nullptr;
    if (!pyramid) {
        UE_LOGW("piramid-gather[host]: the wisp's gather named no pyramid -- not relaying");
        return;
    }
    if (RelayOff()) {
        if (!g_saidRelayOff) {
            g_saidRelayOff = true;
            UE_LOGW("piramid-gather[host]: [dev] the relay is OFF -- the gather is seen and told to nobody");
        }
        return;
    }
    const uint32_t pyramidEid = FindWaEidForActor(pyramid);
    const uint32_t wispEid = FindNpcEidForActor(c.object);
    if (pyramidEid == 0 || wispEid == 0) {
        UE_LOGW("piramid-gather[host]: identity unresolved (pyramidEid=%u wispEid=%u) -- not "
                "relaying (unmirrored wisp? WA element raced?)", pyramidEid, wispEid);
        return;
    }
    coop::net::PyramidGatherPayload p{};
    p.pyramidEid = pyramidEid;
    p.wispEid = wispEid;
    if (s->SendReliable(coop::net::ReliableKind::PyramidGather, &p, sizeof(p))) {
        ++g_relayed;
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
    if (!g_gatherWatched) g_gatherWatched = sg::WatchName(kRowGather, kTagGather, nullptr, &OnGatherPost);
}

bool BrainWatchesLive() {
    for (size_t i = 0; i < kBrainRowCount; ++i)
        if (!sg::NameWatchLive(*kBrain[i], kTagBrainBase + static_cast<int>(i))) return false;
    return true;
}

const char* Tf(bool v) { return v ? "true" : "false"; }

// The live mirror actor of a pyramid or of a wisp by its eid, null while none stands (no mirror yet, or its actor is gone).
void* LivePyramid(uint32_t eid) {
    coop::element::WorldActor* el = coop::element::WaMirrors().Get(eid);
    if (!el || !el->IsMirror()) return nullptr;
    void* actor = el->GetActor();
    return actor && R::IsLiveByIndex(actor, el->GetInternalIdx()) ? actor : nullptr;
}
void* LiveWisp(uint32_t eid) {
    coop::element::Npc* el = coop::element::NpcMirrors().Get(eid);
    void* actor = el ? el->GetActor() : nullptr;
    return actor && R::IsLiveByIndex(actor, el->GetInternalIdx()) ? actor : nullptr;
}

// The commit's entry stands in `graphFn` when its bytes are `let this.isWalking : bool = false`. No fallback: a miss applies
// nothing.
bool EntryStands(void* graphFn) {
    if (graphFn && graphFn == g_entryFn) return g_entryStands;
    g_entryFn = graphFn;
    g_entryStands = graphFn && ue_wrap::script_fingerprint::LetsInstanceBoolAt(graphFn, kEntryGatherCommit, L"isWalking", false);
    if (!g_entryStands && !g_saidEntryBad) {
        g_saidEntryBad = true;
        UE_LOGE("piramid-gather[client]: the pyramid's gather commit is not at %d in this game build%s -- the client cannot "
                "apply the host's gather", kEntryGatherCommit, graphFn ? "" : " (its event graph does not resolve)");
    }
    return g_entryStands;
}

void ApplyGather(const coop::net::PyramidGatherPayload& p);

// A held gather runs again from the top once the mirror it waited on is bound.
void ReplayGather(const uint8_t* bytes, size_t n, int /*senderSlot*/) {
    coop::net::PyramidGatherPayload p{};
    if (n != sizeof p) return;
    std::memcpy(&p, bytes, sizeof p);
    ApplyGather(p);
}

// A mirror the gather names has no actor yet. The reliable stream is ordered, so its spawn came first: the mirror is missing
// only while its bind is deferred (its class loading), and bind_wait holds the gather for that eid. An eid that is not deferred
// has no bind coming, so the gather is counted and dropped, as MTA drops a packet that names an element the client lacks
// (the cite is bind_wait.h's); the wisp's death still arrives through the NPC lane.
void HoldGather(const coop::net::PyramidGatherPayload& p, uint32_t eid) {
    if (coop::element::bind_wait::Hold(eid, kGatherKind, /*senderSlot=*/0, &ReplayGather, &p, sizeof p, /*coalesce=*/true)) {
        g_heldEid = eid;
        UE_LOGI("piramid-gather[client]: held until eid=%u binds (pyramidEid=%u wispEid=%u)", eid, p.pyramidEid, p.wispEid);
        return;
    }
    coop::element::bind_wait::NoteNeverBound(kGatherKind, eid);
}

// The host's verdict applied on the mirrors by running the game's own commit, with no wait on the distance: both inputs the
// commit reads are staged first (the target, and the walking flag its moveAnim(false) undoes), then the pyramid's graph is
// entered at the commit, which runs the gather, latches gathering and starts the montage whose notifies follow.
void ApplyGather(const coop::net::PyramidGatherPayload& p) {
    void* const pyr = LivePyramid(p.pyramidEid);
    void* const wisp = pyr ? LiveWisp(p.wispEid) : nullptr;
    if (!pyr || !wisp) {
        HoldGather(p, pyr ? p.wispEid : p.pyramidEid);
        return;
    }
    if (g_wispTarget.Of(pyr) < 0) {
        UE_LOGW("piramid-gather[client]: the pyramid declares no wispTarget -- the gather is not applied");
        return;
    }
    if (ReadFlag(g_gathering, pyr)) {
        // A duplicate (the join snapshot beside the live relay): the commit already ran, and running it again would start
        // the montage twice.
        UE_LOGI("piramid-gather[client]: the mirror is already gathering (pyramidEid=%u wispEid=%u)", p.pyramidEid, p.wispEid);
        return;
    }
    if (CommitOff()) {
        if (!g_saidCommitOff) {
            g_saidCommitOff = true;
            UE_LOGW("piramid-gather[client]: [dev] the commit is OFF -- the gather is received and never applied");
        }
        return;
    }
    void* const graphFn = ue_wrap::facts::ResolveOn(kRowGraph, R::ClassOf(pyr)).Fn();
    if (!EntryStands(graphFn)) return;
    WriteWispTarget(pyr, wisp);
    WriteFlag(g_isWalking, pyr, true);
    bool called = false;
    {
        ue_wrap::ParamFrame frame(graphFn);
        if (frame.valid() && frame.Set<int32_t>(L"EntryPoint", kEntryGatherCommit)) called = ue_wrap::Call(pyr, frame);
    }
    g_entry = EntryReads{};
    g_entry.applied = true;
    g_entry.called = called;
    g_entry.gatheringNow = ReadFlag(g_gathering, pyr);
    g_entry.notWalking = !ReadFlag(g_isWalking, pyr);
    g_entry.wispGathered = ReadFlag(g_wispGathered, wisp);
    g_entryPyramidEid = p.pyramidEid;
    UE_LOGI("piramid-gather[client]: entry %d called=%s gathering=%s walking=%s wisp-gathered=%s (pyramidEid=%u wispEid=%u)",
            kEntryGatherCommit, Tf(called), Tf(g_entry.gatheringNow), Tf(!g_entry.notWalking), Tf(g_entry.wispGathered),
            p.pyramidEid, p.wispEid);
    if (!called || !g_entry.gatheringNow) {
        // The commit did not take: unstage, so the alive tick can never march on a stale latch.
        if (!g_saidNotTaken) {
            g_saidNotTaken = true;
            UE_LOGW("piramid-gather[client]: the game's gather commit did not take (called=%s gathering=%s) -- the mirror "
                    "does not gather (said once a session)", Tf(called), Tf(g_entry.gatheringNow));
        }
        WriteFlag(g_isWalking, pyr, false);
        WriteWispTarget(pyr, nullptr);
        return;
    }
    // The suck is the wisp's own tick code: the commit's gather latches gathered and no movement and snapshots the mesh
    // start point; the rise itself is the wisp tick's gathered branch, which lerps the mesh toward the pyramid's centre and
    // shrinks it. The NPC mirror parks every non-swarm NPC tick off, so without this the client wisp stays grounded and the
    // pyramid's beams, tied to its centre, stay long. Re-enabling the actor tick is safe: with gathered set the hunt AI is
    // unreachable, movement is off, and every reachable branch is a pure derivation of mirrored state, the same principle as
    // the pyramid mirror's own live tick. The wisp dies seconds later at the montage's notify.
    E::SetActorTickEnabled(wisp, true);
}

// The wisp-target eid cache: the resolve walks the NPC element table (a heap snapshot), fine
// on the rare gather but not at the pose stream's rate. The target changes on the 1 Hz
// seeWisps, gather and delete cadence, so a single pointer-to-eid memo collapses the per-tick
// cost to one pointer compare. Game thread only. One entry suffices: the event spawns one
// pyramid (two alternating pyramids would degrade to a per-tick resolve, not break).
void*    g_lastHostWisp = nullptr;
uint32_t g_lastHostWispEid = 0;

}  // namespace

const ue_wrap::facts::Function& BrainRow(size_t i) { return *kBrain[i]; }

// Every watch this process asked for is live: the brain's four (not asked for under the drill's red arm) and
// the wisp's gather.
bool WatchesLive() {
    return (BrainGateOff() || BrainWatchesLive()) && sg::NameWatchLive(kRowGather, kTagGather);
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    Register();
}

// The gate's own settle, and all that is left to poll: the watches' resolve runs on the game thread, so a tick drives it
// until the gate reports each one live, then never again. A gather waits for nothing here: it is applied at its receive, or
// held by bind_wait for the bind that announces its mirror.
void Tick() {
    if (!g_saidLive) {
        Register();
        sg::ResolvePendingNames();
        if (WatchesLive()) {
            g_saidLive = true;
            UE_LOGI("piramid_sync: the pyramid's brain bodies and the wisp's gather are watched -- a client refuses "
                    "the brain");
        }
    }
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
    // While the mirror is mid-gather the field belongs to the gather choreography (the commit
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
    // is mid-choreography, so the gather is re-sent to this joiner and applied through the same commit (the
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
    g_heldEid = 0;
    g_entry = EntryReads{};
    g_entryPyramidEid = 0;
    // The host target memo: a recycled actor address in a new session must not alias the old
    // session's eid.
    g_lastHostWisp = nullptr;
    g_lastHostWispEid = 0;
    // The drill's counts are per session.
    g_gatherSeen = g_relayed = g_arrived = 0;
    g_saidRelayOff = g_saidCommitOff = g_saidNotTaken = false;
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
    ++g_arrived;
    ApplyGather(payload);
}

DrillReads ReadForDrill() {
    unsigned long long refused = 0;
    for (size_t i = 0; i < kBrainRowCount; ++i) refused += g_refused[i];
    const bool pending = g_heldEid != 0 && coop::element::bind_wait::Holds(g_heldEid, kGatherKind);
    return DrillReads{refused, g_gatherSeen, g_relayed, g_arrived, pending, g_entryPyramidEid, g_entry};
}

bool MirrorGathering(uint32_t pyramidEid) {
    void* const pyr = LivePyramid(pyramidEid);
    return pyr && ReadFlag(g_gathering, pyr);
}

}  // namespace coop::piramid_sync
