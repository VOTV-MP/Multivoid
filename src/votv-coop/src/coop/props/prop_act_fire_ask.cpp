// coop/props/prop_act_fire_ask.cpp -- see coop/props/prop_act_fire_ask.h: the gate rows, the client half and the lifecycle. The
// host half is prop_act_fire_ask_host.cpp.

#include "coop/props/prop_act_fire_ask.h"

#include "prop_act_fire_ask_detail.h"  // co-located private header (src tree, not include/)

#include "coop/building/laid_candle.h"  // a laid candle is a building piece
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_fire.h"
#include "coop/world/salt_rocket_ignite.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::prop_act_fire_ask {
namespace {

namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// prop_C's ignite, on any class: the tools call it on whatever they hit, so the callback decides by the owner.
UE_FACT_FN(kRowIgnite, "prop_act_fire_ask", nullptr, L"ignite", AnyClass);
// The igniting tools' verbs, each the body that is running when its tool calls ignite on what it reaches.
UE_FACT_FN(kRowLighter, "prop_act_fire_ask", L"prop_lighter_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowTorch, "prop_act_fire_ask", L"prop_torch_C", L"playerHitWith", Declared);
UE_FACT_FN(kRowFlamethrower, "prop_act_fire_ask", L"prop_flamethrower_C", L"fireRay", Declared);
UE_FACT_FN(kRowToolIgnite, "prop_act_fire_ask", L"tool_ignite_C", L"init", Declared);
UE_FACT_FN(kRowFlare, "prop_act_fire_ask", L"prop_flare_C",
           L"BndEvt__prop_flare_fire_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
// The sauce's tick pours and ignites. Its row only records the tool and never cancels; a SHARED sauce's tick on a client is
// cancelled by prop_act_curio (the drops and their ignite are the host's), so this row sees the host's ticks and the client's
// non-shared copy (the sauce in its own hand), whose ignite is the one asked of the host.
UE_FACT_FN(kRowSauce, "prop_act_fire_ask", L"prop_sauce_C", L"ReceiveTick", Declared);
// A laid candle's other light verb: the lighter's, and that of a flame standing beside it (another candle's tick).
UE_FACT_FN(kRowCandleAttempt, "prop_act_fire_ask", L"candle_C", L"attemptIgnite", Declared);
// The party demon's own hit: its addDamage calls its own ignite (detail::kHitLights).
UE_FACT_FN(kRowDemonHit, "prop_act_fire_ask", L"prop_partydemon_C", L"addDamage", Declared);

constexpr int kTagIgnite = 0x53524947;  // 'SRIG'
constexpr int kTagCandle = 0x50464108;  // 'PFA' 8
// The tool tags, one per detail::kTools entry in order: 'PFA' 1..6.
constexpr int kToolTags[detail::kToolCount] = {0x50464101, 0x50464102, 0x50464103, 0x50464104, 0x50464105, 0x50464106};

constexpr uint8_t kNoTool = 0xFF;
// A hit's light in the client's queue: one past the tools, with no hand announce to wait for.
constexpr uint8_t kHitTool = static_cast<uint8_t>(detail::kToolCount);
constexpr int kTagHit = 0x50464107;   // 'PFA' 7

// A light waits in the client's queue for the hand announce of its tool, and for the target to be the host's: eight
// clicks, each at most two intents, twice the eight the host serves a sender in its first second.
constexpr int kPendingCap = 16;
// How long a light waits for the host's spawn of a prop this client has just placed. The wait has no edge of its
// own: the drop lane refuses a place silently (coop/props/prop_drop_intent.cpp), so the bound is a protocol deadline,
// the shape of a rocket row's entryLifeMs in coop/shots/shot_rows.h, and 2000 ms is the shots judge's flat window for the
// hand lane's round trip (kHolderWindowMs). MTA answers a
// failed request at once (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3038-3044), but our drop lane
// refuses a place silently, so the wait is bounded instead; the orphan is tracked off-arc in
// TRACKER_OCTOBER_3D_2026.
constexpr uint64_t kPlaceAnswerMs = 2000;
constexpr uint64_t kStatsEveryMs = 60000;

std::atomic<coop::net::Session*> g_session{nullptr};
Counters g_counters{};
Counters g_statsSeen{};
uint64_t g_statsAtMs = 0;

// The running tool of each kind, as its watch last saw it: raw pointers each PRE rewrites, used for identity alone. The object is
// the hand's own: the tool itself, or for the toolgun's ignite tool the toolgun it was made by.
void* g_toolFn[detail::kToolCount] = {};
void* g_toolObj[detail::kToolCount] = {};
// The hit body that last ran for this player's own hit, and its prop: identity alone, rewritten by each PRE (null for any other
// damage).
void* g_hitFn = nullptr;
void* g_hitObj = nullptr;

struct Pending {
    ue_wrap::CachedObjRef target;
    void*                 targetRaw = nullptr;   // identity for the repeat test alone, never dereferenced
    uint8_t               verb = 0;
    uint8_t               tool = 0;
    uint32_t              lookSeq = 0;
    uint64_t              atMs = 0;
};
Pending g_pending[kPendingCap];

// A tool that lights every frame (the flamethrower, the sauce) repeats one (target, verb, tool) light: the host serves a sender four a
// second (detail::kBudget), so one such light is queued at most once, and the next is taken a refill after the last was sent.
struct Sent {
    void*    target = nullptr;
    uint64_t atMs = 0;
};
Sent g_lastSent[detail::kToolCount + 1][2];   // the tools and a hit
constexpr uint64_t kRepeatMs = static_cast<uint64_t>(1000.0f / detail::kBudget.perSecond);
int g_pendHead = 0;
int g_pendCount = 0;
bool g_fullSaid = false;

bool g_notRunSaid = false;

void* g_lastWorld = nullptr;   // identity of the world the queues name; a change clears them

bool g_registered = false;
int  g_refused = 0;       // watches the gate refused at registration: they have no table entry to settle on
bool g_settled = false;

// The red of the fire drill's ask arm (the CLIENT): never set. The light is taken as the player's and dropped, so the host never
// hears of it and the drill must say FAIL (the light was dropped before it was sent).
bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::fire_ask_off);
    return s;
}

// The red of the roll drill's candle arm (the CLIENT): never set. A laid candle is not taken as the host's, so its light runs on
// this client's copy alone and the drill must say FAIL.
bool CandleOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::candle_ask_off);
    return s;
}
bool LaidCandle(void* actor) { return !CandleOff() && coop::laid_candle::IsPiece(actor); }

// The red of the fire drill's firehit arm (the CLIENT): never set. A prop's own hit is not taken as the player's light: its ignite
// is a world fire, cancelled on the copy and asked of no one, so the drill must say FAIL (the hit was not taken as the player's).
bool HitOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::fire_hit_off);
    return s;
}

// Whether `prop`'s own hit body is running on this thread: its ignite is then the hit's.
bool HitRunning(void* prop) { return g_hitFn && g_hitObj == prop && sg::IsBodyActive(g_hitFn); }

// The tool the local player's own verb is running on: the body is active on this thread and its object is the
// engine's hold (the hand actor), not the announce latch.
uint8_t RunningTool() {
    for (uint8_t k = 0; k < detail::kToolCount; ++k)
        if (g_toolFn[k] && g_toolObj[k] && sg::IsBodyActive(g_toolFn[k]) && coop::hand_item::IsLocalHandViewActor(g_toolObj[k]))
            return k;
    return kNoTool;
}

// Whether the light is a repeat of one queued, or of the last one sent for its (verb, tool) inside the host's refill: no allocation, and
// nothing queued.
bool IsRepeat(void* target, uint8_t verb, uint8_t tool) {
    for (int i = 0; i < g_pendCount; ++i) {
        const Pending& e = g_pending[(g_pendHead + i) % kPendingCap];
        if (e.targetRaw == target && e.verb == verb && e.tool == tool) return true;
    }
    const Sent& last = g_lastSent[tool][verb & 1];
    return last.target == target && coop::net::NowMs() - last.atMs < kRepeatMs;
}

void PushPending(void* target, uint8_t verb, uint8_t tool) {
    if (IsRepeat(target, verb, tool)) {
        ++g_counters.repeated;
        return;
    }
    if (g_pendCount >= kPendingCap) {
        ++g_counters.pendingFull;
        if (!g_fullSaid) {
            g_fullSaid = true;
            UE_LOGW("[SALT] %d lights wait to be sent -- the next one is dropped", kPendingCap);
        }
        return;
    }
    Pending& e = g_pending[(g_pendHead + g_pendCount) % kPendingCap];
    e.target.Set(target);
    e.targetRaw = target;
    e.verb = verb;
    e.tool = tool;
    e.lookSeq = coop::hand_item::OwnHandLookSeq();
    e.atMs = coop::net::NowMs();
    ++g_pendCount;
}

void PopPending() {
    g_pending[g_pendHead].target.Reset();
    g_pendHead = (g_pendHead + 1) % kPendingCap;
    --g_pendCount;
}

void ClearPending() {
    while (g_pendCount > 0) PopPending();
    for (auto& perTool : g_lastSent)
        for (Sent& s : perTool) s = Sent{};
}

// A tool's verb runs: the tool, or for the toolgun's ignite tool the toolgun (its `toolgun` argument), is the hand's.
sg::Verdict OnToolPre(const sg::Call& c) {
    for (uint8_t k = 0; k < detail::kToolCount; ++k) {
        if (c.tag != kToolTags[k]) continue;
        void* obj = c.object;
        if (k == 3) {   // the toolgun's ignite tool: its object is a tool actor, the hand's is the toolgun it was given
            static R::ParamOffset sToolgun{L"toolgun"};
            const int32_t off = c.function && c.locals ? sToolgun.Of(c.function) : -1;
            obj = nullptr;
            if (off >= 0) std::memcpy(&obj, c.locals + off, sizeof(obj));
        }
        g_toolFn[k] = c.function;
        g_toolObj[k] = obj;
        break;
    }
    return sg::Verdict::Run;
}

// A prop's own hit runs: its body and its prop, for the ignite inside it, when the damage's causer (`actor`) is this player,
// as mainPlayer's own hit passes itself. Any other damage to the copy is the world's, so the ignite inside it is no light of
// the player's.
sg::Verdict OnHitPre(const sg::Call& c) {
    static R::ParamOffset sActor{L"actor"};
    const int32_t off = c.function && c.locals ? sActor.Of(c.function) : -1;
    void* causer = nullptr;
    if (off >= 0) std::memcpy(&causer, c.locals + off, sizeof(causer));
    const bool own = causer && causer == coop::players::Registry::Get().Local();
    g_hitFn = own ? c.function : nullptr;
    g_hitObj = own ? c.object : nullptr;
    return sg::Verdict::Run;
}

// The owner's own light verb on an active client session does not run: the host performs the light. A refusal the local
// player's own tool caused is queued for the host; any other is a world fire on this client.
sg::Verdict OnIgnitePre(const sg::Call& c) {
    if (!coop::spawn_authority::IsActiveClientSession()) return sg::Verdict::Run;
    return AskLight(c, 1, coop::salt_rocket_ignite::IsRocket(c.object)) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// A laid candle's `attemptIgnite`, by the same rule. The salt rocket's is salt_rocket_ignite's.
sg::Verdict OnCandleAttemptPre(const sg::Call& c) {
    if (!coop::spawn_authority::IsActiveClientSession()) return sg::Verdict::Run;
    return AskLight(c, 0, /*always=*/false) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

struct WatchDef {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
};
constexpr WatchDef kWatches[] = {
    {&kRowIgnite, kTagIgnite, &OnIgnitePre},
    {&kRowCandleAttempt, kTagCandle, &OnCandleAttemptPre},
    {&kRowLighter, kToolTags[0], &OnToolPre},
    {&kRowTorch, kToolTags[1], &OnToolPre},
    {&kRowFlamethrower, kToolTags[2], &OnToolPre},
    {&kRowToolIgnite, kToolTags[3], &OnToolPre},
    {&kRowFlare, kToolTags[4], &OnToolPre},
    {&kRowSauce, kToolTags[5], &OnToolPre},
    {&kRowDemonHit, kTagHit, &OnHitPre},
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

void SettleWatches() {
    if (g_settled || !g_registered) return;
    int live = 0, settled = 0;
    for (const WatchDef& w : kWatches) {
        if (sg::NameWatchLive(*w.row, w.tag)) ++live;
        ++settled;
    }
    // A refused watch is settled dead: it has no table entry, so it is neither live nor settled there.
    if (live == kWatchCount) {
        g_settled = true;
        UE_LOGI("prop_act_fire_ask: the light gates are live (ignite and the igniting tools' verbs)");
    } else if (settled + g_refused == kWatchCount) {
        g_settled = true;
        UE_LOGE("prop_act_fire_ask: %d of %d light gates are dead and %d were refused -- a client's light on a prop stays its own",
                kWatchCount - live - g_refused, kWatchCount, g_refused);
    }
}

// The head first: a light goes once the hand announce of its tool has, and once the target is the host's; the first
// head that must wait holds everything behind it, so a click's attempt and ignite stay in order. The look-seq wait and
// the send retry are each bounded by an edge: the hand lane's next look, and the send's own acceptance.
void TickClient() {
    coop::net::Session* s = detail::SessionPtr();
    if (!s) return;
    while (g_pendCount > 0) {
        const Pending& h = g_pending[g_pendHead];
        void* target = h.target.Get();
        if (!target) {
            ++g_counters.pendingDead;
            PopPending();
            continue;
        }
        // The tool's announce sends it. A look at the hand since the click that left the tool unannounced means it
        // never will be: dropped. No look yet -- the hand lane may not have started -- the light waits. The tool's
        // announce and the use travel separately, the shape the shots outbox holds a report in
        // (coop/shots/shot_outbox.cpp). Source sends them in one command
        // (reference/source-sdk-2013/src/game/client/in_main.cpp:1176); VOTV's hand lane is a separate stream, so the
        // client waits.
        if (h.tool != kHitTool && !coop::hand_item::OwnAnnounced(detail::kTools[h.tool].handClass)) {
            if (coop::hand_item::OwnHandLookSeq() == h.lookSeq) return;
            ++g_counters.notAnnounced;
            PopPending();
            continue;
        }
        // A prop this client has just placed waits for the host's spawn of it, so the light never overtakes the drop
        // intent on the Default lane.
        const EL::ElementId eid = EL::Registry::Get().EidForActor(target);
        if (!EL::Registry::IsAllowedHostAllocatedEid(eid)) {
            if (coop::net::NowMs() - h.atMs < kPlaceAnswerMs) return;
            ++g_counters.unspawned;
            PopPending();
            continue;
        }
        if (AskOff()) {
            ++g_counters.askOff;
            PopPending();
            continue;
        }
        coop::net::PropIgniteIntentPayload p{};
        // A laid candle is named by its building row alone: its save key is no prop's.
        const std::wstring key = LaidCandle(target) ? std::wstring{} : ue_wrap::prop::GetInteractableKeyString(target);
        if (!key.empty() && key != L"None") coop::net::WireKeyFromString(key, p.key);
        p.elementId = static_cast<uint32_t>(eid);
        p.verb = h.verb;
        if (!s->SendReliableToSlot(0, coop::net::ReliableKind::PropIgniteIntent, &p, sizeof(p))) return;
        ++g_counters.sent;
        g_lastSent[h.tool][h.verb & 1] = Sent{h.targetRaw, coop::net::NowMs()};
        PopPending();
    }
}

bool Moved(const Counters& c) {
    const Counters zero{};
    return std::memcmp(&c, &zero, sizeof(c)) != 0;
}

void SayCounters(const char* when) {
    char refused[256];
    size_t n = 0;
    refused[0] = '\0';
    for (int r = 0; r < static_cast<int>(Refusal::Count); ++r) {
        if (g_counters.refused[r] == 0 || n >= sizeof(refused)) continue;
        const int w = std::snprintf(refused + n, sizeof(refused) - n, " %s=%u", RefusalName(static_cast<Refusal>(r)),
                                    g_counters.refused[r]);
        if (w > 0) n += static_cast<size_t>(w);
    }
    const Counters& c = g_counters;
    UE_LOGI("[SALT] ignite lane %s: client playerRefused=%u hitAsked=%u worldRefused=%u pendingFull=%u pendingDead=%u "
            "notAnnounced=%u unspawned=%u askOff=%u repeated=%u sent=%u; host waited=%u performed=%u/%u/%u refused%s", when,
            c.playerRefused, c.hitAsked, c.worldRefused, c.pendingFull, c.pendingDead, c.notAnnounced, c.unspawned, c.askOff,
            c.repeated, c.sent, c.waited, c.performed[0], c.performed[1], c.performed[2], refused);
}

// A new world: every slot's queue and the client's queue are forgotten (they name props of the world that ended).
void OnWorldChange() {
    detail::HostReset();
    ClearPending();
    for (uint8_t k = 0; k < detail::kToolCount; ++k) g_toolFn[k] = g_toolObj[k] = nullptr;
    g_hitFn = g_hitObj = nullptr;
}

}  // namespace

namespace detail {

coop::net::Session* SessionPtr() { return g_session.load(std::memory_order_acquire); }

Counters& MutCounters() { return g_counters; }

bool& NotRunSaid() { return g_notRunSaid; }

}  // namespace detail

const char* RefusalName(Refusal r) {
    switch (r) {
        case Refusal::NotWorldReady: return "not_world_ready";
        case Refusal::Malformed:     return "malformed";
        case Refusal::QueueFull:     return "queue_full";
        case Refusal::Gone:          return "gone";
        case Refusal::NotRocket:     return "not_rocket";
        case Refusal::Reach:         return "reach";
        case Refusal::NoTool:        return "no_tool";
        case Refusal::SenderDead:    return "sender_dead";
        case Refusal::NotHitLit:     return "not_hit_lit";
        case Refusal::Count:         break;
    }
    return "unknown";
}

Counters GetCounters() { return g_counters; }

bool AskLight(const sg::Call& c, uint8_t verb, bool always) {
    if (coop::prop_act_fire::Applying()) return false;   // the fire aspect lighting a copy of the host's burning prop
    if (!coop::spawn_authority::IsActiveClientSession()) return false;
    const bool candle = !always && LaidCandle(c.object);
    if (!always && !candle && !coop::prop_act_fire::IsPropElement(c.object)) return false;
    const uint8_t tool = RunningTool();
    // A flame beside a burning candle only holds its time up, on every machine alike: nothing to ask or refuse.
    if (candle && tool == kNoTool && coop::laid_candle::TimeOf(c.object) > 0.f) return false;
    // A prop's own hit lit it: the player's light, with no tool in the hand.
    if (verb == 1 && tool == kNoTool && HitRunning(c.object) && !HitOff()) {
        PushPending(c.object, detail::kVerbHit, kHitTool);
        ++g_counters.playerRefused;
        ++g_counters.hitAsked;
        return true;
    }
    // The lighter calls both verbs, every other tool only ignite.
    if (tool != kNoTool && (verb == 1 || detail::kTools[tool].attempts)) {
        PushPending(c.object, verb, tool);
        ++g_counters.playerRefused;
    } else {
        ++g_counters.worldRefused;
        // Evidence, bounded: why no tool's scope held for this light (the watch never recorded the verb, its body is not
        // active on this thread, or its object is not the local hand view).
        static int said = 0;
        if (said < 8) {
            ++said;
            for (uint8_t k = 0; k < detail::kToolCount; ++k)
                if (g_toolFn[k] || g_toolObj[k])
                    UE_LOGI("[SALT] world light (verb %u) beside tool %u: fn=%p obj=%p bodyActive=%d handView=%d", verb, k,
                            g_toolFn[k], g_toolObj[k], g_toolFn[k] ? (sg::IsBodyActive(g_toolFn[k]) ? 1 : 0) : -1,
                            g_toolObj[k] ? (coop::hand_item::IsLocalHandViewActor(g_toolObj[k]) ? 1 : 0) : -1);
        }
    }
    return true;
}

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    if (g_registered) return;
    g_registered = true;
    for (const WatchDef& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, w.pre, nullptr)) {
            ++g_refused;
            UE_LOGE("prop_act_fire_ask: the script-body gate refused the watch on %ls::%ls -- that light stays each peer's own",
                    w.row->Class() ? w.row->Class() : L"*", w.row->Name());
        }
}

void Tick() {
    SettleWatches();
    void* const world = ue_wrap::world_identity::CurrentWorld();
    if (world != g_lastWorld) {
        g_lastWorld = world;
        OnWorldChange();
    }
    if (coop::spawn_authority::IsActiveClientSession()) TickClient();
    coop::net::Session* s = detail::SessionPtr();
    if (s && s->running() && s->role() == coop::net::Role::Host) detail::HostServe(*s);
    const uint64_t now = coop::net::NowMs();
    if (now - g_statsAtMs < kStatsEveryMs) return;
    g_statsAtMs = now;
    if (std::memcmp(&g_counters, &g_statsSeen, sizeof(g_counters)) == 0) return;
    g_statsSeen = g_counters;
    SayCounters("stats");
}

void OnDisconnect() {
    if (Moved(g_counters)) SayCounters("at disconnect");
    OnWorldChange();
    g_counters = Counters{};
    g_statsSeen = Counters{};
    g_fullSaid = false;
    g_notRunSaid = false;
}

}  // namespace coop::prop_act_fire_ask
