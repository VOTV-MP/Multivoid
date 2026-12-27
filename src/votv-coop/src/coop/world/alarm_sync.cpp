// coop/world/alarm_sync.cpp -- see coop/world/alarm_sync.h.
//
// Two facts from the blueprint shape this lane:
//   - trigger_alarm_C.runTrigger(owner, index) is natively IDEMPOTENT: it compares
//     IntToBool(index) against `active` and returns when they already agree. Redundant
//     applies are free, and that property is what breaks every echo loop this lane could
//     otherwise create.
//   - It is the only writer of `active`, and every native call site dispatches it
//     EX_LocalVirtualFunction, which ProcessEvent never sees, so the lane watches the body
//     at the script gate and reads `active` either side of it. The callers are the screen
//     test (both on and off), the radar panel's lever (off) and crafting a snusk loaf (on).

#include "coop/world/alarm_sync.h"

#include "coop/dev/state_events_drill.h"  // [dev] the drill's red arm
#include "coop/net/latest_wins.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // coop::players::kMaxPeers
#include "coop/player/roster_ledger.h"     // PerSlotState

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"   // ForEachInstance -- only the trigger_alarm_C instances, not a walk
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/actors/save_record.h"  // ReadFNameAt
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstdint>

namespace coop::alarm_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};

// ---- resolution (game thread; class_ready: set when the class is ready, dropped when it is unlisted) --------------
int32_t g_offActive = -1;        // trigger_alarm_C.active byte offset...
uint8_t g_maskActive = 0;        // ...and its FBoolProperty bit mask (real-bit, never assume 0x01)
void* g_runTriggerFn = nullptr;  // runTrigger(owner: UObject*, index: int)
int32_t g_offKey = -1;           // triggerBase_C.key -- selects WHICH trigger_alarm_C is ours
ue_wrap::class_ready::Group* g_group = nullptr;

bool Resolved() { return ue_wrap::class_ready::IsReady(g_group); }

// trigger_alarm_C is loaded, and again each time it is listed anew (class_ready). Refused when a member is missing.
bool OnReady(void*, void* const* classes) {
    void* const cls = classes[0];
    g_offActive = -1;
    g_maskActive = 0;
    R::FindBoolProperty(cls, L"active", g_offActive, g_maskActive);
    g_runTriggerFn = R::FindFunction(cls, L"runTrigger");
    g_offKey = R::FindPropertyOffset(cls, L"key");
    if (g_offActive >= 0 && g_maskActive != 0 && g_runTriggerFn && g_offKey >= 0) {
        UE_LOGI("alarm_sync: resolved (active=0x%X mask=0x%02X key=0x%X runTrigger=yes)",
                g_offActive, g_maskActive, g_offKey);
        return true;
    }
    UE_LOGW("alarm_sync: resolution INCOMPLETE on a loaded trigger_alarm_C (active=0x%X key=0x%X runTrigger=%s) "
            "-- off for this listing; game version mismatch?", g_offActive, g_offKey, g_runTriggerFn ? "yes" : "no");
    return false;
}

void OnGone(void*) {
    g_offActive = g_offKey = -1;
    g_maskActive = 0;
    g_runTriggerFn = nullptr;
}

// Watches the class once; the callback above answers when it is loaded.
void ResolvePass() {
    if (g_group) return;
    static const wchar_t* const kNames[] = {L"trigger_alarm_C"};
    g_group = ue_wrap::class_ready::Watch(kNames, 1, &OnReady, &OnGone, nullptr);
}

// ---- the live trigger instance, cached and revalidated by internal index so a recycled slot
// cannot be mistaken for it.
//
// SELECTED BY KEY. The map carries more than one trigger_alarm_C: the wired one keeps the
// class default key 'alarmTrigger' and owns the lamp/grate wiring, and a second instance
// carries its own key and no wiring. Taking the first match out of the object array would bind
// whichever the array happened to yield, so this matches the key the game's own callers look
// the trigger up by. Binding nothing is the right answer when no instance carries that key:
// driving the wrong trigger is worse than driving none.
void* g_trigger = nullptr;
R::SlotId g_triggerIdx;
// A search that bound nothing is not repeated for a second: a client's requests while the trigger is unbound, and a
// queued state waiting for it, cost a clock read each, not a search each.
std::chrono::steady_clock::time_point g_nextTriggerSearch{};

// The key the wired trigger keeps (also the class-default key the CDO carries -- see the callback).
struct TriggerSearch { int32_t offKey; void* found; };

void* Trigger() {
    if (!g_trigger || !R::IsLiveAt(g_trigger, g_triggerIdx)) {
        g_trigger = nullptr;
        g_triggerIdx = {};
        if (g_offKey < 0) return nullptr;  // unresolved layout -- cannot tell the two apart
        const auto now = std::chrono::steady_clock::now();
        if (now < g_nextTriggerSearch) return nullptr;
        // Resolve the class fresh from the index for the instance search, not off a cached pointer,
        // matching the old FindObjectsByClass(name) that re-resolved by name too (a cached UClass
        // could in principle be unlisted and re-created at another address). O(1). The offsets are
        // the group's own and are dropped when the class is unlisted.
        void* cls = ue_wrap::object_index::ClassByName(L"trigger_alarm_C");
        if (!cls) return nullptr;  // class not loaded/indexed yet -- keep trying
        // Only the trigger_alarm_C instances, from the object index, not a whole-array
        // FindObjectsByClass per call: an AlarmState flood in a world whose trigger is unbound no
        // longer walks ~250k objects each message. The loop's own checks stay in the
        // callback -- the index lists the class default object, which carries the default key
        // 'alarmTrigger', and the index's tenant check is weaker than IsLive.
        TriggerSearch srch{g_offKey, nullptr};
        ue_wrap::object_index::ForEachInstance(cls, [](void* ctx, void* obj, int32_t index) {
            auto& s = *static_cast<TriggerSearch*>(ctx);
            if (s.found || !obj) return;                                      // keep the first
            if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;      // the CDO's default key
            if (!R::IsLive(obj)) return;                                      // PendingKill/Dying
            if (R::SlotFlags(index) & R::slot_flags::NotYetReadable) return;  // still loading
            if (ue_wrap::save_record::ReadFNameAt(obj, s.offKey) != L"alarmTrigger") return;
            s.found = obj;
        }, &srch);
        if (srch.found) {
            g_trigger = srch.found;
            g_triggerIdx = R::SlotOf(srch.found);
        } else {
            g_nextTriggerSearch = now + std::chrono::seconds(1);
        }
    }
    return g_trigger;
}

bool ReadActive(void* trig, bool& out) {
    if (!trig || g_offActive < 0 || g_maskActive == 0) return false;
    const uint8_t b = *(reinterpret_cast<const uint8_t*>(trig) + g_offActive);
    out = (b & g_maskActive) != 0;
    return true;
}

// ---- the body watch (game thread) -------------------------------------------------------------
constexpr int kAlarmTag = 0x414C524D;  // 'ALRM'
UE_FACT_FN(kRowRunTrigger, "alarm_sync", L"trigger_alarm_C", L"runTrigger", Declared);
bool g_watched = false;
bool g_watchRefusedSaid = false;

int g_openDepth = 0;    // the watched depth of the bound trigger's call whose pre read `active`; 0 = none
bool g_before = false;  // what that pre read
bool g_owed = false;    // the trigger changed here and no send has carried it yet

// This lane's replay of the host's state is nobody's change here: no edge is kept while it runs.
bool g_laneApplying = false;
struct LaneApply {
    explicit LaneApply(bool on) : outer_(g_laneApplying) { g_laneApplying = outer_ || on; }
    ~LaneApply() { g_laneApplying = outer_; }
    LaneApply(const LaneApply&) = delete;
    LaneApply& operator=(const LaneApply&) = delete;
private:
    bool outer_;
};

sg::Verdict OnRunTriggerPre(const sg::Call& c) {
    if (!Resolved() || c.object != Trigger()) return sg::Verdict::Run;
    // A call inside another run of this body is the outer one's to judge. Asked of the gate's own chain: a fault
    // or another watch's Cancel skips the post, so a count kept here could stay raised.
    if (sg::IsBodyActive(c.function)) return sg::Verdict::Run;
    g_openDepth = ReadActive(c.object, g_before) ? c.depth : 0;
    return sg::Verdict::Run;
}

void OnRunTriggerPost(const sg::Call& c) {
    if (c.depth != g_openDepth || c.object != g_trigger) return;
    g_openDepth = 0;
    bool now = false;
    if (!ReadActive(c.object, now) || now == g_before || g_laneApplying) return;
    namespace Drill = coop::dev::state_events_drill;
    if (!Drill::Withholds(Drill::Lane::Alarm)) g_owed = true;
}

void Watch() {
    if (g_watched) return;
    g_watched = sg::WatchName(kRowRunTrigger, kAlarmTag, &OnRunTriggerPre, &OnRunTriggerPost);
    if (g_watched || g_watchRefusedSaid) return;
    g_watchRefusedSaid = true;
    UE_LOGE("alarm_sync: the watch on trigger_alarm_C::runTrigger was refused -- no change of this alarm is told");
}

// A wire state that arrived before the trigger/resolution was ready (a join snapshot can land
// before trigger_alarm_C has loaded) is QUEUED, never dropped -- the
// recurring "op applied before the state it reads is ready" class; Tick drains it.
int g_pendingApply = -1;  // -1 = none; 0/1 = desired state awaiting a ready trigger
bool g_pendingSuppress = false;
bool g_notTakenSaid = false;  // the "replay did not take" warning, said once a session
bool g_refusedSaid = false;   // a refused send said once until one is taken

// Reflected runTrigger(nullptr, active) on the local trigger -- the ONE call that replays the
// whole native fanout (lamps, klaxon, grate, ceiling flicker, setEvent). `suppressDetection`:
// the CLIENT's replay keeps no edge, so the lane-caused flip is not sent back as a local change;
// the HOST leaves it false ON PURPOSE -- the watch sees the flip and Tick does the one canonical
// broadcast fanout (that IS the host relay path for client-originated changes).
void Apply(bool active, bool suppressDetection) {
    void* trig = Resolved() ? Trigger() : nullptr;
    if (!trig || !g_runTriggerFn) {
        g_pendingApply = active ? 1 : 0;
        g_pendingSuppress = suppressDetection;
        UE_LOGI("alarm_sync: apply active=%d QUEUED (trigger/resolution not ready yet -- "
                "Tick drains)",
                active ? 1 : 0);
        return;
    }
    ue_wrap::ParamFrame frame(g_runTriggerFn);
    if (!frame.valid()) return;
    void* owner = nullptr;  // the alarm graph never reads owner (bytecode: only index is used)
    frame.Set(L"owner", owner);
    frame.Set(L"index", static_cast<int32_t>(active ? 1 : 0));
    {
        LaneApply replay(suppressDetection);
        ue_wrap::Call(trig, frame);
    }
    g_pendingApply = -1;
    UE_LOGI("alarm_sync: applied active=%d (native runTrigger replay)", active ? 1 : 0);
    if (suppressDetection) {
        // The field as read back (ProcessEvent is synchronous): a replay the game did not take is said once.
        bool now = active;
        if (ReadActive(trig, now) && now != active && !g_notTakenSaid) {
            g_notTakenSaid = true;  // once a session
            UE_LOGW("alarm_sync: the host's active=%d did not take here -- this copy stays at %d, and nothing is sent",
                    active ? 1 : 0, now ? 1 : 0);
        }
    }
}

// The host's applications of a client's request, per sender (an instrument: the world_latest drill counts them).
coop::roster_ledger::PerSlotState<uint32_t> g_clientApplies;

// The host applies a client's request natively WITHOUT suppressing detection: the watch sees the flip and Tick
// broadcasts to everyone, the originator included, whose re-apply is a native no-op while the host holds its newest
// request; a sender with a request owed is shown the host's older state until it is paid. MTA leaves the source out of
// its relay of a client's element data (CGame.cpp:2759-2771); this lane's one broadcast serves the host's own scan
// and every client's request alike.
void ApplyClientRequest(int slot, bool active) {
    UE_LOGI("alarm_sync: client slot=%d requests active=%d", slot, active ? 1 : 0);
    Apply(active, /*suppressDetection=*/false);
    ++g_clientApplies[slot];
}

// The trigger's state, or false when the lane is unresolved or no trigger is bound.
bool ReadCurrent(bool& out) {
    if (!Resolved()) return false;
    void* trig = Trigger();
    return trig && ReadActive(trig, out);
}

// A client's requests, the newest kept at a pace (coop/net/latest_wins.h). Its sender sends one edge per change,
// latest wins, and a request that changes the trigger runs the alarm's whole fanout: two at once, then one a
// second. An unchanged request costs the trigger's byte. MTA applies a client's element data at once (CGame.cpp:2757);
// paced here for the fanout's cost.
constexpr coop::net::IntentBudget kRequestBudget{2.0f, 1.0f};
struct PendingAlarm {
    bool active = false;
    coop::net::LatestWins pace;
};
coop::roster_ledger::PerSlotState<PendingAlarm> g_pending;

// True when the trigger reads `active` already; an unreadable trigger counts as changed.
bool Holds(bool active) {
    bool cur = false;
    return ReadCurrent(cur) && cur == active;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    Watch();
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!s->connected()) {
        g_owed = false;  // a change with nobody to tell is dropped
        return;
    }
    ResolvePass();
    // A queued wire state (it arrived before the trigger was ready), once the trigger is bound.
    if (g_pendingApply >= 0 && Resolved() && Trigger()) Apply(g_pendingApply != 0, g_pendingSuppress);
    // What is sent is the trigger as it stands now, not as it was at the change: a state of the host's replayed here while
    // the send was refused is newer than this copy's own change, and the old one would turn the host's alarm back.
    bool active = false;
    if (!g_owed || !ReadCurrent(active)) return;
    // The host's edge (its own scan or press, or a client request it applied) is the canonical broadcast fanout. A
    // client's is its own change (its scan fired ON early, its player pressed Stop; a lane replay keeps none) and
    // goes to the host, which applies it natively and broadcasts from its own watch.
    const bool host = s->role() == coop::net::Role::Host;
    coop::net::AlarmStatePayload p{};
    p.active = active ? 1 : 0;
    if (!s->SendReliable(coop::net::ReliableKind::AlarmState, &p, sizeof(p))) {
        if (!g_refusedSaid) {
            g_refusedSaid = true;
            UE_LOGW("alarm_sync: active=%d not taken by the send -- tried again each tick", p.active);
        }
        return;
    }
    if (host) UE_LOGI("alarm_sync: host broadcast active=%d", p.active);
    else UE_LOGI("alarm_sync: client local transition active=%d -> host", p.active);
    g_owed = false;
    g_refusedSaid = false;
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != coop::net::Role::Host) return;
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    if (!Resolved()) return;  // no world yet -> nothing to snapshot; the first transition delivers
    g_nextTriggerSearch = {};  // one-shot, no retry: a miss latched a moment ago must not skip a trigger now bound
    void* trig = Trigger();
    bool active = false;
    if (!trig || !ReadActive(trig, active)) return;
    coop::net::AlarmStatePayload p{};
    p.active = active ? 1 : 0;
    // Unconditional (even active=0): the joiner's transferred save can arrive already-ON --
    // the explicit current state + the natively idempotent apply absorb both orders.
    if (s->SendReliableToSlot(slot, coop::net::ReliableKind::AlarmState, &p, sizeof(p)))
        UE_LOGI("alarm_sync: connect-snapshot -- sent active=%d to slot %d", p.active, slot);
    else
        UE_LOGW("alarm_sync: connect-snapshot to slot %d send FAILED", slot);
}

void OnReliable(const coop::net::AlarmStatePayload& payload, int senderPeerSlot) {
    if (!GT::IsGameThread()) {
        UE_LOGW("alarm_sync: OnReliable off-game-thread -- dropping");
        return;
    }
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    const bool active = payload.active != 0;
    ResolvePass();
    if (s->role() == coop::net::Role::Host) {
        // A client's local transition, the newest kept at the request budget's pace.
        if (senderPeerSlot < 1 || senderPeerSlot >= static_cast<int>(coop::players::kMaxPeers)) return;
        PendingAlarm& pend = g_pending[senderPeerSlot];
        if (Holds(active)) {
            pend.pace.Withdraw();
            return;
        }
        pend.active = active;
        if (pend.pace.Offer(kRequestBudget, coop::net::NowMs())) ApplyClientRequest(senderPeerSlot, active);
    } else {
        if (senderPeerSlot != 0) {
            UE_LOGW("alarm_sync: AlarmState from non-host senderPeerSlot=%d -- dropping",
                    senderPeerSlot);
            return;
        }
        Apply(active, /*suppressDetection=*/true);
    }
}

void DevForce(bool active) {
    // Test/dev seam (RULE-2-exempt diagnostics): drive the local native trigger exactly like
    // the radar would -- the lane's watch then does the real detection and the send, so the e2e
    // exercises the SHIPPING path, not a shortcut.
    GT::Post([active] {
        ResolvePass();
        Apply(active, /*suppressDetection=*/false);
    });
}

void PayOwed(coop::net::Session& session) {
    if (session.role() != coop::net::Role::Host) return;
    uint64_t now = 0;  // read once, and only when a request is owed
    for (int slot = 1; slot < static_cast<int>(coop::players::kMaxPeers); ++slot) {
        PendingAlarm& pend = g_pending[slot];
        if (!pend.pace.Owed()) continue;
        if (Holds(pend.active)) {  // the host's own scan or another client got there first
            pend.pace.Withdraw();
            continue;
        }
        if (now == 0) now = coop::net::NowMs();
        if (pend.pace.Due(kRequestBudget, now)) ApplyClientRequest(slot, pend.active);
    }
}

uint32_t ClientApplies(int slot) { return g_clientApplies[slot]; }

bool ReadLocalActive(bool& out) {
    ResolvePass();  // the lane's tick asks for the class only once a peer is connected
    return ReadCurrent(out);
}

void OnDisconnect() {
    g_trigger = nullptr;
    g_triggerIdx = {};
    g_nextTriggerSearch = {};
    g_openDepth = 0;
    g_owed = false;
    g_pendingApply = -1;
    g_pendingSuppress = false;
    g_notTakenSaid = false;
    g_refusedSaid = false;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::alarm_sync
