// coop/creatures/walker_gaze_host.cpp -- see coop/creatures/walker_gaze_host.h.

#include "coop/creatures/walker_gaze_host.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/walker_graph.h"
#include "coop/creatures/walker_target.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/slot_mask.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>

namespace coop::walker_gaze_host {
namespace {

namespace E = ue_wrap::engine;
namespace PL = coop::players;
namespace R = ue_wrap::reflection;
namespace UH = ue_wrap::ufunction_hook;
namespace WG = coop::walker_graph;
namespace WT = coop::walker_target;

// The two natives the walker's tick judges its gaze with: the game's frustum test of the mesh's bounds, and the mesh's own
// WasRecentlyRendered (declared on a base of the skeletal mesh component, so the row names the component the walker holds).
UE_FACT_FN(kRowFrustum, "walker_gaze_host", L"bpCodeLib", L"isBoxInFrustum", Declared);
UE_FACT_FN(kRowRendered, "walker_gaze_host", L"SkeletalMeshComponent", L"WasRecentlyRendered", Dispatch);

// The host holds up to five walkers.
constexpr size_t kMaxWalkers = 8;

// One held walker: its key (a message names it so) and the slots whose latest word is "seen".
struct Entry {
    void*              actor;
    int32_t            index;
    int32_t            serial;
    coop::net::WireKey key;
    PL::SlotMask       seen;
};
Entry  g_entries[kMaxWalkers];
size_t g_count = 0;
bool   g_fullSaid = false;

// The hooks: installed once for the process, armed while the graph is pinned and some entry has a bit set. `g_graph` is what
// each hook's one pointer compare reads.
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
enum Reason : int { kUnknownKey, kBadFlag, kReasons };
const char* const kReasonText[kReasons] = {
    "no held walker has that key (a walker's ordinary end makes every guest that saw it say unseen for it)",
    "the flag is not 0 or 1"};
uint32_t g_refused[kReasons];
bool     g_said[kReasons];

// The level changes the log has said: per slot, when it last did, how many came since (a line a second a slot at most, whatever
// the walker) and the latest level with its walker, so the changes held back are written with the level they ended on.
struct LevelLog {
    uint64_t           lastMs = 0;
    uint32_t           held = 0;
    bool               seen = false;
    coop::net::WireKey key{};
};
constexpr uint64_t kLevelLogEveryMs = 1000;
LevelLog g_levelLog[coop::players::kMaxPeers];

// The changes held back for `slot`, written now with the level the slot's last change left. Called where the changes stop
// coming (a leaver, the session's end), so a burst never ends with its last level unsaid.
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

// The entry's walker is still the actor it was made for. A level change is not announced by the death seam, so an entry can
// outlive its actor; the test reads the object array only, never the actor.
bool Alive(const Entry& e) {
    return R::SlotSerial(e.index) == e.serial && R::IsLiveByIndex(e.actor, e.index);
}

Entry* Find(void* walker) {
    for (size_t i = 0; i < g_count; ++i)
        if (g_entries[i].actor == walker) return &g_entries[i];
    return nullptr;
}

void Rearm();

void Remove(Entry* e) {
    *e = g_entries[--g_count];
    Rearm();
}

// An actor's place from its root in memory where the root is unattached, through the engine otherwise (as explosion_parking
// reads a prop's).
bool Locate(void* actor, ue_wrap::FVector& out) {
    return E::TryGetRootLocationRaw(actor, out) || E::TryGetActorLocation(actor, out);
}

// Whether a guest's look holds the walker of `e` at this read: some slot says "seen", its player lives and its body stands within
// reach of the walker.
bool SeenByAGuest(const Entry& e) {
    // The mannequin drill's red: only the hunted player's look counts, so the drill's observer cannot stop the walker.
    static const bool s_redTargetOnly =
        coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_other_viewer";
    if (e.seen.None()) return false;
    ue_wrap::FVector to{};
    if (!Locate(e.actor, to)) return false;
    for (int s = 0; s < PL::kMaxPeers; ++s) {
        if (!e.seen.Has(s)) continue;
        const uint8_t slot = static_cast<uint8_t>(s);
        if (s_redTargetOnly && slot != WT::TargetOf(e.actor)) continue;
        if (PL::Registry::Get().LifeOf(slot) != PL::PuppetLife::Alive) continue;
        ue_wrap::FVector from{};
        void* const      body = WT::ClientBody(slot);
        if (!body || !Locate(body, from)) continue;
        const float dx = from.X - to.X, dy = from.Y - to.Y, dz = from.Z - to.Z;
        if (std::sqrt(dx * dx + dy * dy + dz * dz) <= kWalkerGazeReachCm) return true;
    }
    return false;
}

// Answer a gaze read of the walker `walker` true while a guest's look holds it; else the native's result stands, which is the
// host's own look. `result` is the native's return slot, a one-byte bool.
void Answer(void* walker) {
    Entry* e = Find(walker);
    void*  result = UH::CurrentResult();
    if (!e || !result) return;
    if (!Alive(*e)) {
        Remove(e);  // an entry that outlived its actor
        return;
    }
    if (SeenByAGuest(*e)) *static_cast<uint8_t*>(result) = 1;
}

// The post hooks, game thread inside the engine's own calls. The first thing each does is one compare of the calling frame's
// function with the walker's graph, which every other caller of the native fails: per call of any other caller that is the
// frame read and the compare, and with no guest's look on a walker the hooks are disarmed and the forwarder pays one load and a
// branch.
void OnFrustumPost(void* /*context*/, void* source, void* /*result*/) {
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    void* const           graph = g_graph.load(std::memory_order_relaxed);
    if (frame.function != graph || !graph) return;
    if (!In(g_frustumSites, frame.codeOffset)) return;
    Answer(source);
}

void OnRenderedPost(void* /*context*/, void* source, void* /*result*/) {
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    void* const           graph = g_graph.load(std::memory_order_relaxed);
    if (frame.function != graph || !graph) return;
    if (!In(g_renderedSites, frame.codeOffset)) return;
    Answer(source);
}

void Disarm() {
    g_graph.store(nullptr, std::memory_order_relaxed);
    if (!g_armed) return;
    UH::SetArmed(g_frustumFn, &OnFrustumPost, false);
    UH::SetArmed(g_renderedFn, &OnRenderedPost, false);
    g_armed = false;
}

// Whether some live walker's entry has a bit set.
bool AnyWord() {
    for (size_t i = 0; i < g_count; ++i)
        if (g_entries[i].seen.Any() && Alive(g_entries[i])) return true;
    return false;
}

// Armed while the graph is pinned and some entry has a bit set: asked again at every change of a bit, at an entry's end and at
// a leave.
void Rearm() {
    // The mannequin drill's red: the host never answers the walker's gaze reads for a guest's look, so they stay the host's own
    // and the drill's stop step must FAIL.
    static const bool s_redNoRoute = coop::config::ResolveEnum(::coop::config_registry::rows::mannequin_drill) == "no_gaze_route";
    if (s_redNoRoute || !g_heldGraph || g_heldGraph != g_pinnedGraph || !g_hooked || !AnyWord()) {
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

void Make(void* walker) {
    for (size_t i = 0; i < g_count;) {
        if (Alive(g_entries[i])) ++i;
        else g_entries[i] = g_entries[--g_count];
    }
    if (g_count >= kMaxWalkers) {
        if (!g_fullSaid) {
            g_fullSaid = true;
            UE_LOGW("walker_gaze_host: %zu walkers are held -- another is judged by the host's camera alone (said once)",
                    kMaxWalkers);
        }
        return;
    }
    const std::wstring key = ue_wrap::prop::GetKeyString(walker);
    if (key.empty()) {
        UE_LOGW("walker_gaze_host: walker %p has no key -- a client's gaze cannot be named for it", walker);
        return;
    }
    Entry& e = g_entries[g_count++];
    e = Entry{walker, R::InternalIndexOf(walker), 0, {}, {}};
    e.serial = R::SlotSerial(e.index);
    coop::net::WireKeyFromString(key, e.key);
}

// The target module's held set: an entry from a walker's claim to its end. A walker that is ending is compared and never read
// through here.
void OnHeldChanged(void* walker, bool held) {
    if (held) {
        Make(walker);
        Rearm();  // the sweep in Make may have ended an entry that had a bit set
        return;
    }
    if (Entry* e = Find(walker)) Remove(e);
}

// A change of a slot's level, logged at most once a second per slot with the changes held back since (a guest that toggles as
// fast as the lane carries costs the host one counter bump per word, not one log write).
void LogLevel(uint8_t slot, bool seen, const coop::net::WireKey& key) {
    LevelLog& log = g_levelLog[slot];
    log.seen = seen;
    log.key = key;
    const uint64_t now = coop::net::NowMs();
    if (now - log.lastMs < kLevelLogEveryMs) {
        ++log.held;
        return;
    }
    log.lastMs = now;
    if (log.held > 0)
        UE_LOGI("walker_gaze_host: slot %d %s walker '%ls' (%u more change(s) since the last line not logged)",
                static_cast<int>(slot), seen ? "sees" : "no longer sees", coop::net::StringFromWireKey(key).c_str(), log.held);
    else
        UE_LOGI("walker_gaze_host: slot %d %s walker '%ls'", static_cast<int>(slot), seen ? "sees" : "no longer sees",
                coop::net::StringFromWireKey(key).c_str());
    log.held = 0;
}

void Refuse(Reason why, uint8_t slot) {
    ++g_refused[why];
    if (g_said[why]) return;
    g_said[why] = true;
    // A walker's end is ordinary, so its guests' last words are information; a flag out of range is a warning.
    if (why == kUnknownKey) {
        UE_LOGI("walker_gaze_host: a WalkerSeen from slot %d is refused: %s (counted, said once)", static_cast<int>(slot),
                kReasonText[why]);
        return;
    }
    UE_LOGW("walker_gaze_host: a WalkerSeen from slot %d is refused: %s (counted, said once)", static_cast<int>(slot),
            kReasonText[why]);
}

}  // namespace

void Install(coop::net::Session& session) {
    UE_ASSERT_GAME_THREAD("walker_gaze_host::Install");
    if (session.role() != coop::net::Role::Host || g_subscribed) return;
    g_subscribed = true;
    WT::SubscribeHeldChanged(&OnHeldChanged);
    WT::SubscribeGraph(&OnGraph);
}

void OnSeen(const coop::net::WalkerSeenPayload& p, uint8_t senderSlot) {
    if (p.seen > 1) return Refuse(kBadFlag, senderSlot);
    Entry* e = nullptr;
    for (size_t i = 0; i < g_count; ++i)
        if (SameKey(g_entries[i].key, p.key) && Alive(g_entries[i])) {
            e = &g_entries[i];
            break;
        }
    if (!e) return Refuse(kUnknownKey, senderSlot);
    if (e->seen.Has(senderSlot) == (p.seen != 0)) return;  // a word that repeats the level held costs this one compare
    if (p.seen) e->seen.Set(senderSlot);
    else e->seen.Clear(senderSlot);
    LogLevel(senderSlot, p.seen != 0, p.key);
    Rearm();
}

bool SeenBy(void* walker, uint8_t slot) {
    const Entry* e = Find(walker);
    return e && e->seen.Has(slot);
}

void OnPeerLeft(uint8_t slot) {
    if (slot >= PL::kMaxPeers) return;
    FlushLevel(slot);
    for (size_t i = 0; i < g_count; ++i) g_entries[i].seen.Clear(slot);
    Rearm();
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
    g_count = 0;
    g_fullSaid = false;
    g_heldGraph = nullptr;
    Disarm();
}

}  // namespace coop::walker_gaze_host
