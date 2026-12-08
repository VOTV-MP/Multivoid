// coop/creatures/walker_gaze_host.cpp -- see coop/creatures/walker_gaze_host.h.

#include "coop/creatures/walker_gaze_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/walker_gaze.h"
#include "coop/creatures/walker_graph.h"
#include "coop/creatures/walker_target.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/slot_mask.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::walker_gaze_host {
namespace {

namespace E = ue_wrap::engine;
namespace GT = ue_wrap::game_thread;
namespace PL = coop::players;
namespace R = ue_wrap::reflection;
namespace UH = ue_wrap::ufunction_hook;
namespace WG = coop::walker_graph;
namespace WT = coop::walker_target;

// The two natives the walker's tick judges its gaze with: the game's frustum test of the mesh's bounds, and the mesh's own
// WasRecentlyRendered (declared on a base of the skeletal mesh component, so the row names the component the walker holds).
UE_FACT_FN(kRowFrustum, "walker_gaze_host", L"bpCodeLib", L"isBoxInFrustum", Declared);
UE_FACT_FN(kRowRendered, "walker_gaze_host", L"SkeletalMeshComponent", L"WasRecentlyRendered", Dispatch);

// A held walker and its client viewers. `claimed`: the slot's latest word is "seen". `seen`: a claim the host has admitted
// (the sender alive, its puppet within reach). A claim not admitted yet is tried again at each of the sender's poses, because
// a client sends a word only when its level changes: a claim refused once would otherwise never come back.
struct Entry {
    void*              actor;
    int32_t            index;
    int32_t            serial;
    coop::net::WireKey key;
    PL::SlotMask       seen;
    PL::SlotMask       claimed;
    uint32_t           gazeReads;
};
std::vector<Entry> g_entries;
coop::net::Session* g_session = nullptr;

// The hooks: installed once for the process, armed while an entry exists and the graph is pinned. `g_graph` is what each hook's
// one pointer compare reads.
std::atomic<void*> g_graph{nullptr};
void*              g_heldGraph = nullptr;    // the target module's word
void*              g_pinnedGraph = nullptr;  // the graph the sites were read from
WG::Calls          g_frustumSites;
WG::Calls          g_renderedSites;
void*              g_frustumFn = nullptr;
void*              g_renderedFn = nullptr;
bool               g_hooked = false;
bool               g_armed = false;
bool               g_subscribed = false;

// Why a word is refused: counted for the session and said once each.
enum Reason : int { kInactiveSender, kUnknownKey, kTooFar, kBadPayload, kReasons };
const char* const kReasonText[kReasons] = {"the sender is not a live, ready client", "no active walker has that key",
                                          "the sender's puppet is out of reach or cannot be placed", "invalid key or flag"};
uint32_t g_refused[kReasons];
bool     g_said[kReasons];

// The level changes the log has said: per slot, when it last did, how many came since (a line a second a slot at most) and the
// latest level with its walker, so the changes held back are written with the level they ended on.
struct LevelLog {
    uint64_t           lastMs = 0;
    uint32_t           held = 0;
    bool               seen = false;
    coop::net::WireKey key{};
};
constexpr uint64_t kLevelLogEveryMs = 1000;
LevelLog g_levelLog[coop::players::kMaxPeers];

// The changes held back for `slot`, written now with the level the slot's last change left. Called where the changes stop
// coming, so a burst ends with its last level logged.
void FlushLevel(uint8_t slot) {
    LevelLog& log = g_levelLog[slot];
    if (log.held == 0) return;
    UE_LOGI("walker_gaze_host: slot %d %s walker '%ls' (%u change(s) since the last line not logged)", static_cast<int>(slot),
            log.seen ? "sees" : "no longer sees", coop::net::StringFromWireKey(log.key).c_str(), log.held);
    log.held = 0;
    log.lastMs = coop::net::NowMs();
}

void FlushAllLevels() {
    for (uint8_t s = 0; s < coop::players::kMaxPeers; ++s) FlushLevel(s);
}

bool In(const WG::Calls& calls, int32_t end) {
    const int n = calls.found < WG::kMaxCalls ? calls.found : WG::kMaxCalls;
    for (int i = 0; i < n; ++i)
        if (calls.ends[i] == end) return true;
    return false;
}

bool SameKey(const coop::net::WireKey& a, const coop::net::WireKey& b) {
    return a.len == b.len && std::memcmp(a.data, b.data, a.len) == 0;
}

bool Alive(const Entry& e) {
    return R::SlotSerial(e.index) == e.serial && R::InternalIndexOf(e.actor) == e.index;
}

Entry* Find(void* walker) {
    for (Entry& e : g_entries)
        if (e.actor == walker) return &e;
    return nullptr;
}

void Rearm();

void Remove(Entry* e) {
    *e = g_entries.back();
    g_entries.pop_back();
    Rearm();
}

// The host's world.walker_any_gaze, followed through its subscription (the hooks read it on every gaze read).
std::atomic<bool> g_anyGaze{true};
void ResolveAnyGaze() {
    g_anyGaze.store(coop::config::ResolveFlag(::coop::config_registry::rows::world_walker_any_gaze), std::memory_order_relaxed);
}

// Any gaze (the default): a client viewer makes both native reads true, and with none the game's read of the host's camera
// stands. Hunted gaze only: while a client is the walker's target its level answers both reads, the host's camera included;
// a host target, or none, leaves the game's own read.
void Answer(void* walker) {
    Entry* e = Find(walker);
    void*  result = UH::CurrentResult();
    if (!e || !result) return;
    if (!Alive(*e)) {
        Remove(e);  // an entry that outlived its actor
        return;
    }
    if (g_anyGaze.load(std::memory_order_relaxed)) {
        if (e->seen.Any()) *static_cast<uint8_t*>(result) = 1;
    } else {
        const uint8_t target = WT::TargetOf(walker);
        if (target != PL::kPeerIdHost && target < PL::kMaxPeers) *static_cast<uint8_t*>(result) = e->seen.Has(target) ? 1 : 0;
    }
    ++e->gazeReads;
}

// The post hooks, game thread inside the engine's own calls. The first thing each does is one compare of the calling frame's
// function with the walker's graph, which every other caller of the native fails: per call of any other caller that is the
// frame read and the compare, and with no held walker the hooks are disarmed and the forwarder pays one load and a
// branch.
void OnFrustumPost(void* /*context*/, void* source, void* /*result*/) {
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    void* const           graph = g_graph.load(std::memory_order_relaxed);
    if (frame.function != graph || !graph) return;
    if (!GT::IsGameThread() || !In(g_frustumSites, frame.codeOffset)) return;
    Answer(source);
}

void OnRenderedPost(void* /*context*/, void* source, void* /*result*/) {
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    void* const           graph = g_graph.load(std::memory_order_relaxed);
    if (frame.function != graph || !graph) return;
    if (!GT::IsGameThread() || !In(g_renderedSites, frame.codeOffset)) return;
    Answer(source);
}

void Disarm() {
    g_graph.store(nullptr, std::memory_order_relaxed);
    if (!g_armed) return;
    UH::SetArmed(g_frustumFn, &OnFrustumPost, false);
    UH::SetArmed(g_renderedFn, &OnRenderedPost, false);
    g_armed = false;
}

// Armed while a walker is held and the graph is pinned.
void Rearm() {
    // The mannequin drill's red: client levels do not reach the walker's gaze reads,
    // and the drill's stop step must FAIL.
    static const bool s_redNoRoute = coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_gaze_route";
    if (s_redNoRoute || g_entries.empty() || !g_heldGraph || g_heldGraph != g_pinnedGraph || !g_hooked) {
        Disarm();
        return;
    }
    g_graph.store(g_heldGraph, std::memory_order_relaxed);
    if (g_armed) return;
    g_armed = UH::SetArmed(g_frustumFn, &OnFrustumPost, true) && UH::SetArmed(g_renderedFn, &OnRenderedPost, true);
}

// The graph's calls of both natives, pinned once per graph, and the hooks installed once for the process. A graph that does not
// give both leaves the walker's gaze reads to the game, so the walker freezes on the host's camera as in single player.
void Pin(void* graph) {
    if (graph == g_pinnedGraph) return;
    g_pinnedGraph = nullptr;
    const ue_wrap::facts::Resolved frustum = ue_wrap::facts::Resolve(kRowFrustum);
    const ue_wrap::facts::Resolved rendered = ue_wrap::facts::Resolve(kRowRendered);
    if (!frustum || !rendered || !WG::FindCalls(graph, frustum.Fn(), g_frustumSites) ||
        !WG::FindCalls(graph, rendered.Fn(), g_renderedSites)) {
        UE_LOGE("walker_gaze_host: the walker's graph or a gaze native did not resolve -- a walker freezes on the host's camera");
        return;
    }
    if (g_frustumSites.found < 1 || g_frustumSites.found > WG::kMaxCalls || g_renderedSites.found < 1 ||
        g_renderedSites.found > WG::kMaxCalls) {
        UE_LOGE("walker_gaze_host: %d frustum call(s) and %d rendered call(s) in the walker's graph (1 to %d of each are "
                "expected) -- a walker freezes on the host's camera", g_frustumSites.found, g_renderedSites.found, WG::kMaxCalls);
        return;
    }
    if (!g_hooked) {
        if (!UH::InstallPostHook(frustum, &OnFrustumPost, /*armed=*/false) ||
            !UH::InstallPostHook(rendered, &OnRenderedPost, /*armed=*/false)) {
            UE_LOGE("walker_gaze_host: a gaze seam did not install -- a walker freezes on the host's camera");
            return;
        }
        g_frustumFn = frustum.Fn();
        g_renderedFn = rendered.Fn();
        g_hooked = true;
    }
    g_pinnedGraph = graph;
    UE_LOGI("walker_gaze_host: the walker reads its gaze at %d frustum site(s), the first ending at offset %d, and %d rendered "
            "site(s), the first ending at %d", g_frustumSites.found, g_frustumSites.ends[0], g_renderedSites.found,
            g_renderedSites.ends[0]);
}

// The target module's word: the walker graph while a walker is held, null when none is.
void OnGraph(void* graph) {
    g_heldGraph = graph;
    if (graph) Pin(graph);
    Rearm();
}

void Add(void* walker) {
    const std::wstring key = ue_wrap::prop::GetKeyString(walker);
    if (key.empty()) {
        UE_LOGW("walker_gaze_host: walker %p has no key -- a client's gaze cannot be named for it", walker);
        return;
    }
    Entry& e = g_entries.emplace_back();
    e.actor = walker;
    e.index = R::InternalIndexOf(walker);
    e.serial = R::SlotSerial(e.index);
    coop::net::WireKeyFromString(key, e.key);
    Rearm();
}

void OnHeldChanged(void* walker, bool held) {
    if (held) {
        Add(walker);
    } else if (Entry* e = Find(walker)) {
        Remove(e);
    }
}

// An actor's place from its root in memory where the root is unattached, through the engine otherwise (as explosion_parking
// reads a prop's).
bool Locate(void* actor, ue_wrap::FVector& out) {
    return E::TryGetRootLocationRaw(actor, out) || E::TryGetActorLocation(actor, out);
}

// A change of a slot's level, logged at most once a second per slot with the changes held back since (a viewer that toggles as
// fast as the lane carries costs the host one counter bump per word, not one log write).
void LogLevel(uint8_t slot, bool seen, const coop::net::WireKey& key) {
    LevelLog&      log = g_levelLog[slot];
    // Held changes belong to the walker whose key they were held under: a change of walker writes them first.
    if (log.held > 0 && !SameKey(log.key, key)) FlushLevel(slot);
    log.seen = seen;
    log.key = key;
    const uint64_t now = coop::net::NowMs();
    if (now - log.lastMs < kLevelLogEveryMs) {
        ++log.held;
        return;
    }
    log.lastMs = now;
    if (log.held > 0)
        UE_LOGI("walker_gaze_host: slot %d %s walker '%ls' (%u more change(s) in the last second not logged)", static_cast<int>(slot),
                seen ? "sees" : "no longer sees", coop::net::StringFromWireKey(key).c_str(), log.held);
    else
        UE_LOGI("walker_gaze_host: slot %d %s walker '%ls'", static_cast<int>(slot), seen ? "sees" : "no longer sees",
                coop::net::StringFromWireKey(key).c_str());
    log.held = 0;
}

void Refuse(Reason why, uint8_t slot) {
    ++g_refused[why];
    if (g_said[why]) return;
    g_said[why] = true;
    UE_LOGW("walker_gaze_host: a WalkerSeen from slot %d is refused: %s (counted, said once)", static_cast<int>(slot),
            kReasonText[why]);
}

bool ReadyClient(uint8_t slot) {
    if (!g_session || slot == PL::kPeerIdHost || slot >= PL::kMaxPeers ||
        !g_session->IsSlotConnected(slot) || !g_session->IsSlotWorldReady(slot)) return false;
    const auto& row = coop::roster_ledger::Get(slot);
    return row.occupied() && row.bornGeneration == g_session->peerGenerationForSlot(slot);
}

// Admit `slot`'s claim on `e` when its puppet is within reach. `say`: a refusal is counted (a word's first judgement); a retry
// at a pose is quiet.
void Admit(Entry& e, uint8_t slot, bool say) {
    ue_wrap::FVector from{}, to{};
    void* const body = WT::ClientBody(slot);
    const float reach = coop::walker_gaze::kWalkerGazeReachCm;
    bool near = body && Locate(body, from) && Locate(e.actor, to);
    if (near) {
        const float dx = from.X - to.X, dy = from.Y - to.Y, dz = from.Z - to.Z;
        near = dx * dx + dy * dy + dz * dz <= reach * reach;
    }
    if (!near) {
        if (say) Refuse(kTooFar, slot);
        return;
    }
    e.seen.Set(slot);
    LogLevel(slot, true, e.key);
}

// A death drops the slot's admitted levels and keeps its claims: the claims are admitted again at its first live pose.
void OnLife(uint8_t slot, bool alive) {
    if (alive || slot >= PL::kMaxPeers) return;
    FlushLevel(slot);
    for (Entry& e : g_entries) e.seen.Clear(slot);
}

// The sender's pose: each claim of it not admitted yet is tried again, from a live pose only.
void OnPose(uint8_t slot, const coop::net::PoseSnapshot& pose) {
    if (g_entries.empty() || slot >= PL::kMaxPeers || pose.healthFrac <= 0) return;
    bool ready = false, asked = false;
    for (Entry& e : g_entries) {
        if (!e.claimed.Has(slot) || e.seen.Has(slot)) continue;
        if (!asked) {
            asked = true;
            ready = ReadyClient(slot);
        }
        if (!ready) return;
        if (Alive(e)) Admit(e, slot, false);
    }
}

}  // namespace

void Install(coop::net::Session& session) {
    UE_ASSERT_GAME_THREAD("walker_gaze_host::Install");
    if (session.role() != coop::net::Role::Host) return;
    g_session = &session;
    if (g_subscribed) return;
    g_subscribed = true;
    coop::config::Subscribe(::coop::config_registry::rows::world_walker_any_gaze, &ResolveAnyGaze);
    ResolveAnyGaze();
    WT::SubscribeHeldChanged(&OnHeldChanged);
    WT::SubscribeGraph(&OnGraph);
    coop::puppet_events::AddLifeListener(&OnLife);
    coop::puppet_events::AddPoseListener(&OnPose);
}

void OnSeen(const coop::net::WalkerSeenPayload& p, uint8_t senderSlot) {
    if (p.seen > 1 || p.key.len == 0 || p.key.len > sizeof(p.key.data) || p._pad[0] || p._pad[1] || p._pad[2])
        return Refuse(kBadPayload, senderSlot);
    if (!ReadyClient(senderSlot)) return Refuse(kInactiveSender, senderSlot);
    Entry* e = nullptr;
    for (Entry& entry : g_entries)
        if (SameKey(entry.key, p.key) && Alive(entry)) {
            e = &entry;
            break;
        }
    if (!e) {
        if (p.seen) Refuse(kUnknownKey, senderSlot);
        return;
    }
    if (!p.seen) {
        e->claimed.Clear(senderSlot);
        if (!e->seen.Has(senderSlot)) return;
        e->seen.Clear(senderSlot);
        LogLevel(senderSlot, false, p.key);
        return;
    }
    if (e->seen.Has(senderSlot)) return;
    // The drill's red suppresses a non-target client's report so step 9 must fail.
    static const bool s_redTargetOnly =
        coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_other_viewer";
    if (s_redTargetOnly && WT::TargetOf(e->actor) != senderSlot) return;
    e->claimed.Set(senderSlot);
    // A puppet not yet born, or dead on the host's copy, holds the claim for its first live pose (OnPose).
    if (PL::Registry::Get().LifeOf(senderSlot) != PL::PuppetLife::Alive) return;
    Admit(*e, senderSlot, true);
}

bool SeenBy(void* walker, uint8_t slot) {
    const Entry* e = Find(walker);
    return e && slot < PL::kMaxPeers && e->seen.Has(slot);
}

uint32_t GazeReads(void* walker) {
    const Entry* e = Find(walker);
    return e ? e->gazeReads : 0;
}

void OnPeerLeft(uint8_t slot) {
    if (slot >= coop::players::kMaxPeers) return;
    FlushLevel(slot);
    for (Entry& e : g_entries) {
        e.seen.Clear(slot);
        e.claimed.Clear(slot);
    }
}

void OnDisconnect() {
    for (int i = 0; i < kReasons; ++i)
        if (g_refused[i] > 0) UE_LOGI("walker_gaze_host: %u WalkerSeen refused over the session: %s", g_refused[i], kReasonText[i]);
    for (int i = 0; i < kReasons; ++i) {
        g_refused[i] = 0;
        g_said[i] = false;
    }
    FlushAllLevels();
    for (LevelLog& l : g_levelLog) l = LevelLog{};
    g_session = nullptr;
    g_entries.clear();
    g_heldGraph = nullptr;
    Disarm();
}

}  // namespace coop::walker_gaze_host
