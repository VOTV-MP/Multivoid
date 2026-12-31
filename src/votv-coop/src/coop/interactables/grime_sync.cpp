// coop/interactables/grime_sync.cpp -- see coop/interactables/grime_sync.h; the substrate of the surface grime lane. The hub's
// pass over every grime decal, the two verbs that lower a decal's dirt, and the save replay that deletes and respawns the
// level's own decals. A fall is seen at the verbs that make one, watched on the script gate before and after their bodies:
// grime_C::clean (a sponge stroke, the rain) and the wall fixer's repair of a crack (wallFixer_fix), the two verbs that lower
// `process`. A verb that takes it below zero destroys the decal inside its body; the engine's end of play reports that
// destroy with its reason (coop/element/death_seam), so a wipe to destruction and a sublevel's stream-out are told apart by
// what the engine says, never by where the camera stands. What a pass found and what a fall did are the role's: the host's
// elements (coop/interactables/grime_decal_host) name every decal, and every change on the wire names an element.

#include "coop/interactables/grime_sync.h"

#include "coop/config/config.h"
#include "coop/interactables/grime_census.h"
#include "coop/interactables/grime_decal_client.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/interactables/grime_decal_wire.h"
#include "coop/interactables/grime_judge.h"
#include "coop/interactables/washer_reach.h"
#include "coop/net/session.h"
#include "coop/player/item_activate.h"  // HashClassName

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "coop/element/object_scan_hub.h"  // the shared sliced scan pass

#include <atomic>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace coop::grime_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace G = ue_wrap::grime;
namespace E = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

bool IsClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Client;
}

uint32_t BitsOf(float f) {
    uint32_t b;
    std::memcpy(&b, &f, sizeof(b));
    return b;
}

// What the lane has done, for Tallies. Written on the game thread, read on any.
std::atomic<uint32_t> g_replays{0}, g_passes{0}, g_lowered{0}, g_endsSent{0}, g_streamedEnds{0}, g_passGen{0};
// A save replay's window: open from its begin until kReplayWindowPasses index passes have completed after it. The ends the
// host's funnel counts inside it are the ones the replay's deletes can have caused (Tallies counts only those as lowered).
// `g_loweredAtOpen` is what had been counted when it opened, for the line that says what it counted.
std::atomic<bool> g_replayWindow{false};
constexpr uint32_t kReplayWindowPasses = 3;
uint32_t g_loweredAtOpen = 0;

// The pass: the decals the hub matched, each as a slot-and-serial reference with its place when the role had not met it, handed to
// the role at the pass's end.
std::vector<FoundDecal> g_found;
size_t g_total = 0;   // the decals the last full pass found, and the tail passes' newcomers since
// The begin sequence number counts the passes begun; a pass that ends records its own as completed, so a reader can ask whether a
// pass that began after some moment has finished (the host's drain waits on one).
uint32_t g_beginSeq = 0, g_activeBegin = 0, g_completedBegin = 0;
// Bumped as a save replay begins (OnLoadObjects): a pass begun before it found the decals the replay deletes.
uint32_t g_replayEpoch = 0;
uint32_t g_passEpoch = 0;

bool ProbeLog() {
    static const bool s_enabled = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_log);
    return s_enabled;
}

// What the full pass found, once per world, handed to the census (coop/interactables/grime_census), which says the places
// that more than one decal holds and the values their decals hold; with grime_key_measure, every full pass is measured too. The
// census reads every decal's place again (a reflected call each) for one log line, so it runs under the grime_log row alone.
void Census(uint32_t worldGen) {
    static uint32_t s_gen = 0;
    const bool first = s_gen != worldGen;
    const bool report = first && ProbeLog();
    if ((!report && !coop::grime_census::Measuring()) || g_found.empty()) return;
    s_gen = worldGen;
    std::vector<void*> decals;
    decals.reserve(g_found.size());
    for (const FoundDecal& f : g_found)
        if (void* const actor = f.ref.Get()) decals.push_back(actor);
    if (report) coop::grime_census::Report(decals);
    coop::grime_census::MeasurePass(decals, first);
}

void HubPassBegin(void*, bool) {
    g_activeBegin = ++g_beginSeq;
    g_found.clear();
    g_passEpoch = g_replayEpoch;
}

// Whether this peer's role holds no element or index entry for `decal` yet, so its place must be read. A peer with no session
// indexes nothing.
bool NeedsPlace(void* decal) {
    if (IsHost()) return coop::grime_decal_host::EidOf(decal) == coop::element::kInvalidId;
    return IsClient() && !coop::grime_decal_client::Knows(decal);
}

// The hub slices the pass at about a millisecond a frame, and this runs per matched decal: the place reads of a new decal are
// spent here, never in the pass's end (a first full pass finds a thousand).
void HubMatch(void*, void* obj) {
    if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;  // skip the CDO (alloc-free)
    if (!R::IsLive(obj)) return;
    FoundDecal f;
    f.ref.Set(obj);
    if (NeedsPlace(obj)) NamePlace(obj, f);
    g_found.push_back(std::move(f));
}

size_t HubPassComplete(void*, bool isFull, uint32_t worldGen) {
    if (g_passEpoch != g_replayEpoch) {  // a save replay began inside this pass: what it found is being deleted
        g_found.clear();
        return g_total;
    }
    if (g_passGen.load(std::memory_order_relaxed) != worldGen) {   // a new world counts its passes from none
        g_passGen.store(worldGen, std::memory_order_relaxed);
        g_passes.store(0, std::memory_order_relaxed);
    }
    g_passes.fetch_add(1, std::memory_order_relaxed);
    if (isFull) Census(worldGen);
    if (isFull) g_total = g_found.size();
    else g_total += g_found.size();
    if (IsHost()) coop::grime_decal_host::OnPass(g_found, isFull);
    else coop::grime_decal_client::OnPass(g_found, isFull);
    g_completedBegin = g_activeBegin;
    if (ProbeLog())
        UE_LOGI("grime: %s pass found %zu decal(s) (%zu known)", isFull ? "full" : "tail", g_found.size(), g_total);
    // The replay's window closes with its kReplayWindowPasses-th pass.
    if (g_passes.load(std::memory_order_relaxed) >= kReplayWindowPasses && g_replayWindow.exchange(false, std::memory_order_relaxed))
        UE_LOGI("grime: the save replay's window closes after %u passes -- %u end(s) counted in it", kReplayWindowPasses,
                g_lowered.load(std::memory_order_relaxed) - g_loweredAtOpen);
    g_found.clear();
    return g_total;
}

void RegisterWithScanHub() {
    static bool sDone = false;
    if (sDone) return;
    sDone = true;
    coop::element::scan_hub::Register(coop::element::scan_hub::Consumer{
        "grime", nullptr, &G::EnsureResolved, &G::IsGrime,
        &HubPassBegin, &HubMatch, &HubPassComplete, /*settleScans*/ 2});
}

UE_FACT_FN(kRowClean, "grime_sync", nullptr, L"clean", AnyClass);
UE_FACT_FN(kRowWallFixerFix, "grime_sync", nullptr, L"wallFixer_fix", AnyClass);
constexpr int kTagGrimeClean = 0x4752494D;  // 'GRIM'
constexpr int kTagGrimeFix   = 0x47524958;  // 'GRIX'
bool g_watchTried = false;

// The save replay: the gamemode's loadObjects deletes the level's own decals and spawns the save's in their places. Those
// deletes are no wipe: as the replay begins, the host's elements are retired without an end, so a rehost in the same game
// process comes up with its grime (Ghezra/Multivoid#36).
UE_FACT_FN(kRowLoadObjects, "grime_sync", L"mainGamemode_C", L"loadObjects", Declared);
constexpr int kTagGrimeReplay = 0x47524C4F;  // 'GRLO'

// The rehost churn's red arm: the replay is counted but the lane forgets nothing, so each replay destroy goes through the end
// funnel and is counted as lowered.
bool ReplayWatchOff() {
    static const bool off = ::coop::config::ResolveFlag(::coop::config_registry::rows::grime_replay_watch_off);
    return off;
}

sg::Verdict OnLoadObjectsPre(const sg::Call&) {
    g_replays.fetch_add(1, std::memory_order_relaxed);
    g_replayWindow.store(true, std::memory_order_relaxed);
    g_loweredAtOpen = g_lowered.load(std::memory_order_relaxed);
    g_passes.store(0, std::memory_order_relaxed);
    UE_LOGI("grime: the save replay begins -- %zu decal element(s) held, the replay watch is %s, the window is open",
            coop::grime_decal_host::Held(), ReplayWatchOff() ? "OFF" : "on");
    if (ReplayWatchOff()) return sg::Verdict::Run;
    ++g_replayEpoch;
    g_found.clear();
    g_total = 0;
    const size_t retired = coop::grime_decal_host::OnReplayBegin();
    UE_LOGI("grime: %zu decal element(s) retired; the replay's deletes are no wipe", retired);
    return sg::Verdict::Run;
}

// The decal a verb is running on and its process before the body. A verb never nests on one decal.
void* g_lowering = nullptr;
float g_before = 0.f;

sg::Verdict OnLowerPre(const sg::Call& call) {
    g_lowering = nullptr;
    if (IsClient() && call.object && G::IsGrime(call.object) && coop::washer_reach::IsHostsDrop(call)) return sg::Verdict::Cancel;
    if (call.object && G::IsGrime(call.object) && G::ReadProcess(call.object, g_before)) {
        g_lowering = call.object;
        // The body carries the judge's scope bit: on a client a destroy the seam holds inside it is told from any other by
        // the frame that makes it, and asks the host (coop/interactables/grime_judge).
        if (const uintptr_t bit = coop::grime_judge::OpenVerb()) sg::MarkScope(call, bit);
    }
    return sg::Verdict::Run;
}

// After the body: the process it left. A verb that took it below zero destroys the decal inside the body; on the host that
// end of play is the end funnel's (coop/interactables/grime_decal_host). On a client the destroy was held: the process
// stands below zero, which the game's clean leaves for the destroy to settle, so the held decal is written to zero here, the
// stroke's own report.
void OnLowerPost(const sg::Call& call) {
    if (!g_lowering || call.object != g_lowering) return;
    g_lowering = nullptr;
    const bool held = coop::grime_judge::TakeHeld(call.object);
    if (!R::IsLive(call.object)) {
        // The destroy ran inside the verb. On the host its end of play is the funnel's. On a client whose hold did not go on the
        // decal is already dead: zero is asked after the fact, so the host still ends it.
        if (!IsHost() && coop::grime_judge::HoldIsOff()) coop::grime_decal_client::OnLocalFall(call.object, 0.f);
        return;
    }
    float cur = 0.f;
    if (held) {
        if (!G::WriteProcessAndApply(call.object, 0.f)) return;
    } else if (!G::ReadProcess(call.object, cur) || cur >= g_before) {
        return;  // an uncleanable decal
    }
    if (IsHost()) coop::grime_decal_host::OnFall(call.object, cur);
    else coop::grime_decal_client::OnLocalFall(call.object, cur);
}

}  // namespace

bool NamePlace(void* decal, FoundDecal& out) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(decal, at)) return false;
    out.key = coop::grime_decal_wire::PlaceKey{coop::item_activate::HashClassName(R::ClassNameOf(decal).c_str()), BitsOf(at.X),
                                               BitsOf(at.Y), BitsOf(at.Z)};
    ue_wrap::FRotator r{};
    E::TryGetActorRotation(decal, r);   // an unread rotation is the zero rotator, the identity
    E::RotatorToQuat(r.Pitch, r.Yaw, r.Roll, out.q[0], out.q[1], out.q[2], out.q[3]);
    out.named = true;
    return true;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::grime_decal_host::Install(session);
    coop::grime_decal_client::Install(session);
    RegisterWithScanHub();  // the hub builds the pass on its own cadence
    if (g_watchTried) return;
    g_watchTried = true;
    // The two lowering verbs' watches and the save replay's. A name watch matches the verb on any class; the pre half keeps
    // only a grime decal. A refusal is final for this game build: one attempt, the outcome said once.
    const bool clean = sg::WatchName(kRowClean, kTagGrimeClean, &OnLowerPre, &OnLowerPost);
    const bool fix = sg::WatchName(kRowWallFixerFix, kTagGrimeFix, &OnLowerPre, &OnLowerPost);
    const bool replay = sg::WatchName(kRowLoadObjects, kTagGrimeReplay, &OnLoadObjectsPre, nullptr);
    if (clean && fix && replay)
        UE_LOGI("grime_sync: the clean, wall-fix and save-replay watches are registered");
    else
        UE_LOGE("grime_sync: a watch was refused (clean=%d fix=%d replay=%d) -- a grime lowering is not the host's alone",
                clean ? 1 : 0, fix ? 1 : 0, replay ? 1 : 0);
}

void Tick() {
    coop::grime_decal_wire::Flush();
    if (!G::EnsureResolved()) return;
    RegisterWithScanHub();  // safety net for any order where Tick precedes Install
    coop::grime_decal_host::Tick();
    coop::grime_decal_client::Tick();
}

void IndexNow(void* decal) { coop::grime_decal_host::MintQuiet(decal); }

uint32_t PassBeginSeq() { return g_beginSeq; }
uint32_t CompletedPassBegin() { return g_completedBegin; }

void CountEnd(bool streamedOut) {
    if (streamedOut) g_streamedEnds.fetch_add(1, std::memory_order_relaxed);
    else g_endsSent.fetch_add(1, std::memory_order_relaxed);
    if (g_replayWindow.load(std::memory_order_relaxed)) g_lowered.fetch_add(1, std::memory_order_relaxed);
}

Tally Tallies() {
    return Tally{g_replays.load(std::memory_order_relaxed), g_passes.load(std::memory_order_relaxed),
                 g_lowered.load(std::memory_order_relaxed), g_endsSent.load(std::memory_order_relaxed),
                 g_passGen.load(std::memory_order_relaxed), g_streamedEnds.load(std::memory_order_relaxed)};
}

}  // namespace coop::grime_sync
