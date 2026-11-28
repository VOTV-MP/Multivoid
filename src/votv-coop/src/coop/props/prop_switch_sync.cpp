// coop/props/prop_switch_sync.cpp -- see coop/props/prop_switch_sync.h.
//
// 0.9.0n. The desk lamp, floor lamp, wall lights and hot plate flip `active` in their actionOptionIndex (the lamps also in
// playerHandUse_RMB, the wall light in wirePass) and run `upd`; the hot plate's action 8 is its switch and its action 5 steps
// its `power` (0..4). The spotlight head flips `active` in toggleLight, which its action, its right click and its tripod's
// "use" end in; the tripod (prop_spotlight_C) holds the head as its child actor `lighhead`. The beacon sets `isActive` in
// `open`. prop_smokeDetec_C sets `isActive` from `alarm`'s `activate`: its once-a-second timer runs `check`, which sounds it
// when `checkFire` finds a fire in its sphere, and its action 5 silences it; a client's own `check` is cancelled, since the
// host's fires are the shared ones. The host reads each switch where `upd`, `open` or `alarm` ends. A client's press is refused where it enters and asked of
// the host, as MTA's server judges a client's change and sends the value back when it cancels (CGame.cpp:2715-2790,
// Packet_CustomData). The judge is the project's own (a per-sender IntentQueue, IntentTarget::Resolve), as
// coop/interactables/coffee_intent. A joiner's states ride PropSwitchState apart from the prop's birth, where MTA puts them
// in the add packet (CEntityAddPacket.cpp:178): the plate's switch is in no save record, and a lamp's record lands at the
// prop lane's own pace.

#include "coop/props/prop_switch_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's three red arms
#include "coop/element/element.h"
#include "coop/element/intent_authority.h"
#include "coop/element/registry.h"
#include "coop/net/intent_queue.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/props/prop_record_claims.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <utility>
#include <vector>

namespace coop::prop_switch_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RF = coop::requester_feedback;

UE_FACT_FN(kRowDesk, "prop_switch_sync", L"prop_deskLamp_C", L"upd", Declared);
UE_FACT_FN(kRowFloor, "prop_switch_sync", L"prop_floorlamp_C", L"upd", Declared);
UE_FACT_FN(kRowWall, "prop_switch_sync", L"prop_lightIntWall1_C", L"upd", Declared);
UE_FACT_FN(kRowSpot, "prop_switch_sync", L"prop_spotlightHead_C", L"upd", Declared);
UE_FACT_FN(kRowPad, "prop_switch_sync", L"prop_cookingPad_C", L"upd", Declared);
UE_FACT_FN(kRowBeacon, "prop_switch_sync", L"prop_beacon_C", L"Open", Declared);
UE_FACT_FN(kRowSmoke, "prop_switch_sync", L"prop_smokeDetec_C", L"alarm", Declared);
UE_FACT_FN(kRowSmokeCheck, "prop_switch_sync", L"prop_smokeDetec_C", L"check", Declared);
constexpr int kTagSmokeCheck = 0x50535790;

// The presses' entries, watched where the player's verb enters: the action menu's function by name (every class's, so the
// callback gates on the switched classes first), the lamps' right click, and the spotlight head's own toggle, which its
// action, its right click and its tripod's "use" all end in.
UE_FACT_FN(kRowAction, "prop_switch_sync", nullptr, L"actionOptionIndex", AnyClass);
UE_FACT_FN(kRowDeskRmb, "prop_switch_sync", L"prop_deskLamp_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowFloorRmb, "prop_switch_sync", L"prop_floorlamp_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowToggle, "prop_switch_sync", L"prop_spotlightHead_C", L"toggleLight", Declared);

struct Kind {
    const ue_wrap::facts::Function* row;
    const wchar_t* cls;
    const wchar_t* field;  // the switch
    const wchar_t* setFn;  // set through this function's bool `setParam`; null: the field written, then `upd` run
    const wchar_t* setParam;
    bool gateAtSetFn;      // the press is refused at `setFn`'s own pre (the beacon's `open`), not at the action menu
    bool level;            // carries the hot plate's heat level, its int `power`
    uint8_t switchAction;  // the action menu's number that flips the switch (0: none; a `gateAtSetFn` kind is gated there)
    uint8_t levelAction;   // and the one that steps the level (0: none)
    bool offOnly;          // a client may ask it off, never on (the smoke alarm: the host's fires sound it)
};
const Kind kKinds[] = {
    {&kRowDesk, L"prop_deskLamp_C", L"active", nullptr, nullptr, false, false, 5, 0, false},
    {&kRowFloor, L"prop_floorlamp_C", L"active", nullptr, nullptr, false, false, 4, 0, false},
    {&kRowWall, L"prop_lightIntWall1_C", L"active", nullptr, nullptr, false, false, 4, 0, false},
    {&kRowSpot, L"prop_spotlightHead_C", L"active", nullptr, nullptr, false, false, 4, 0, false},
    {&kRowPad, L"prop_cookingPad_C", L"active", nullptr, nullptr, false, true, 8, 5, false},
    {&kRowBeacon, L"prop_beacon_C", L"isActive", L"Open", L"condition", true, false, 0, 0, false},
    {&kRowSmoke, L"prop_smokeDetec_C", L"isActive", L"alarm", L"activate", false, false, 5, 0, true},
};
constexpr size_t kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
constexpr size_t kSpotKind = 3;
constexpr int kTagBase = 0x50535700;     // 'PSW' + the kind's index
// The classes whose save record carries the switch at bools[1][0]: the head's own record, the tripod's (its head's `active`).
constexpr const wchar_t* kRecordCarriers[] = {L"prop_deskLamp_C", L"prop_floorlamp_C", L"prop_lightIntWall1_C",
                                              L"prop_spotlightHead_C", L"prop_spotlight_C", L"prop_beacon_C"};

struct PressWatch {
    const ue_wrap::facts::Function* row;
    bool action;  // the watch reads the action menu's number
};
const PressWatch kPress[] = {
    {&kRowAction, true},
    {&kRowDeskRmb, false},
    {&kRowFloorRmb, false},
    {&kRowToggle, false},
};
constexpr size_t kPressCount = sizeof(kPress) / sizeof(kPress[0]);
constexpr int kTagPress = 0x50535780;    // + the press watch's index

// The lane's reach: the use trace's length, mainPlayer's armLength, 200 by default (the game's weapon table can replace
// it for a held weapon). The authority adds the prop's bounds and its allowance for a puppet's pose lagging its sender.
constexpr float kReachUU = 200.f;
// A press is a click, so an honest sender's rate is a few a second at the most: the bound is only felt by a stalled or
// flooding client, and past it an ask waits in the queue.
constexpr N::IntentBudget kBudget{4.0f, 4.0f};
constexpr size_t   kMaxPending   = 8;
constexpr uint64_t kRefusalSayMs = 10000;
constexpr int kMaxLevel = 4;             // the hot plate steps its level modulo 5
// What a world can hold of switched props, with room: a joiner is sent one state per switched prop, so a state held for a
// copy not bound yet is one of these, and a bound that is passed is said and counted, never taken silently.
constexpr size_t kMaxHeld = 4096;
constexpr size_t kMaxSeen = 4096;
constexpr size_t kMaxAsked = 256;        // presses asked and not yet answered, per client
constexpr uint64_t kRetryMs = 250;       // a held state that the prop's own body did not take yet is offered again

N::Session* g_session = nullptr;
bool g_watched = false;
bool g_settled = false;
void* g_applying = nullptr;  // CLIENT: the prop a host's state is being applied to; its own `open` asks nothing
Counts g_counts;
uint64_t g_heldDropSayMs = 0;
bool g_seenFullSaid = false;
uint64_t g_nextRetryMs = 0;

// The switch drill's reds (developer knobs, off): the host refuses every ask; the host sends a joiner no snapshot; the host
// does not measure the sender's reach; the host sounds an offOnly kind (the smoke alarm) for a client's ask.
bool HostRefuseOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_host_refuse);
    return s;
}
bool SnapshotOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_snapshot_off);
    return s;
}
bool ReachOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_reach_off);
    return s;
}
bool OffOnlyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::switch_offonly_off);
    return s;
}

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

// Each kind's class, asked again when the class set moves.
void* g_bases[kKindCount] = {};
void RefreshBases() {
    static uint64_t s_set = ~0ull, s_unlist = ~0ull;
    const uint64_t set = OI::ClassSetVersion(), unlist = OI::ClassUnlistVersion();
    if (set == s_set && unlist == s_unlist) return;
    s_set = set;
    s_unlist = unlist;
    for (size_t i = 0; i < kKindCount; ++i) g_bases[i] = OI::ClassByName(kKinds[i].cls);
}

// The kind of a live prop, or -1 for one that is no switched prop.
int KindOf(void* obj) {
    if (!obj || !R::IsLive(obj)) return -1;
    RefreshBases();
    void* const cls = R::ClassOf(obj);
    for (size_t i = 0; i < kKindCount; ++i)
        if (g_bases[i] && R::IsDescendantOfAny(cls, &g_bases[i], 1)) return static_cast<int>(i);
    return -1;
}

// The switch, and the level where the kind carries one.
struct State {
    bool on = false;
    uint8_t level = 0;
    bool operator==(const State& o) const { return on == o.on && level == o.level; }
};

int32_t* LevelOf(void* obj, int kind) {
    if (!kKinds[kind].level) return nullptr;
    static R::InstanceOffset s_level(L"power");
    const int32_t off = s_level.Of(obj);
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(obj) + off) : nullptr;
}

bool ReadState(void* obj, int kind, State& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || kind < 0 || !R::FindBoolProperty(R::ClassOf(obj), kKinds[kind].field, off, mask) || off < 0) return false;
    out.on = (*(static_cast<uint8_t*>(obj) + off) & mask) != 0;
    const int32_t* const lv = LevelOf(obj, kind);
    out.level = lv && *lv >= 0 && *lv <= kMaxLevel ? static_cast<uint8_t>(*lv) : 0;
    return true;
}

void* ObjectAt(void* obj, R::InstanceOffset& field) {
    const int32_t off = obj ? field.Of(obj) : -1;
    void* const v = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(obj) + off) : nullptr;
    return v && R::IsLive(v) ? v : nullptr;
}

uint32_t EidOf(void* obj) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(obj);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// A prop's name on the wire: its own element id, or a spotlight head's tripod's with `head` set. False for none yet.
bool Address(void* obj, int kind, N::PropSwitchPayload& p) {
    p.eid = EidOf(obj);
    p.head = 0;
    if (p.eid) return true;
    if (kind != static_cast<int>(kSpotKind)) return false;
    static R::InstanceOffset s_tripod(L"tripod");
    void* const tripod = ObjectAt(obj, s_tripod);
    p.eid = tripod ? EidOf(tripod) : 0u;
    p.head = 1;
    return p.eid != 0;
}

// The switched prop an element's actor stands for: the actor, or with `head` set the head child of the tripod.
void* Switched(void* actor, bool head) {
    if (!actor || !head) return actor;
    static R::InstanceOffset s_head(L"lighhead");
    return ObjectAt(actor, s_head);
}

void* Resolve(const N::PropSwitchPayload& p) {
    return Switched(EL::LiveActorOfType(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop), p.head != 0);
}

// The state set on this copy through the prop's own body: `open(condition)`, or the fields written and `upd` run. True when
// the body ran; whether it changed anything is the caller's to read back, as the beacon's `open` does nothing while its
// animation plays.
// The switch's click, as the press plays it on the presser's machine (the floor lamp's and the wall lights' action, the
// spotlight's toggleLight: `lightswitch` at the prop, volume 0.25, att_default). An apply writes the field and runs `upd`,
// which plays nothing, so the click is played here for a switch another player pressed. The beacon's `open` plays its
// own; the desk lamp and the hot plate have none.
void PlayClick(void* obj, int kind) {
    if (kind != 1 && kind != 2 && kind != static_cast<int>(kSpotKind)) return;
    static ue_wrap::CachedObjRef s_sound, s_att;
    void* sound = s_sound.Get();
    if (!sound) {
        for (const wchar_t* cls : {L"SoundCue", L"SoundWave"})
            for (void* o : R::FindObjectsByClass(cls))
                if (o && R::NameEquals(R::NameOf(o), L"lightswitch")) sound = o;
        s_sound.Set(sound);
    }
    void* att = s_att.Get();
    if (!att) {
        att = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
        s_att.Set(att);
    }
    ue_wrap::FVector at{};
    if (!sound || !E::TryGetActorLocation(obj, at)) return;
    ue_wrap::engine::PlaySoundAtLocation(obj, sound, at, att, 0.25f, 1.f);
    static uint32_t s_n = 0;
    if (++s_n <= 8) UE_LOGI("prop_switch: the %ls's click played here at (%.0f,%.0f,%.0f) (#%u)", kKinds[kind].cls, at.X, at.Y, at.Z, s_n);
// The state set on this copy through the prop's own body: `open(condition)`, or the fields written and `upd` run.
bool Apply(void* obj, int kind, const State& st) {
    void* const cls = R::ClassOf(obj);
    if (kKinds[kind].setFn) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(cls, kKinds[kind].setFn));
        if (!f.valid()) return false;
        f.Set<bool>(kKinds[kind].setParam, st.on);
        return ue_wrap::Call(obj, f);
    }
    int32_t off = -1;
    uint8_t mask = 0;
    if (!R::FindBoolProperty(cls, kKinds[kind].field, off, mask) || off < 0) return false;
    uint8_t& b = *(static_cast<uint8_t*>(obj) + off);
    b = st.on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    if (int32_t* const lv = LevelOf(obj, kind)) *lv = st.level;
    void* const upd = R::FindDispatchFunctionCached(cls, L"upd");
    return upd && R::CallFunction(obj, upd, nullptr);
}

// The state last sent, per prop (HOST): `upd` also runs for the cord's plug and the like, which change no switch.
struct Seen {
    ue_wrap::CachedObjRef ref;
    State st;
};
std::vector<Seen> g_seen;

Seen* FindSeen(void* obj) {
    for (Seen& s : g_seen)
        if (s.ref.Is(obj)) return &s;
    return nullptr;
}

// Records `st` for `obj`; false when it was recorded so already. Past kMaxSeen a state is not recorded, so it is sent every
// time: said once, since that costs messages and never a state.
bool Note(void* obj, const State& st) {
    Seen* s = FindSeen(obj);
    if (s) {
        if (s->st == st) return false;
        s->st = st;
        return true;
    }
    for (size_t i = 0; i < g_seen.size();)
        if (!g_seen[i].ref.Alive()) g_seen.erase(g_seen.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    if (g_seen.size() >= kMaxSeen) {
        if (!g_seenFullSaid) {
            g_seenFullSaid = true;
            UE_LOGW("prop_switch: HOST %zu switched props are known -- the rest are sent on every upd", kMaxSeen);
        }
        ++g_counts.seenFull;
        return true;
    }
    g_seen.emplace_back();
    g_seen.back().ref.Set(obj);
    g_seen.back().st = st;
    return true;
}

bool SendState(void* obj, int kind, const State& st, int slot) {
    N::PropSwitchPayload p{};
    if (!g_session || !g_session->connected() || !Address(obj, kind, p)) return false;
    p.on = st.on ? 1 : 0;
    p.level = st.level;
    const bool ok = slot >= 0 ? g_session->SendReliableToSlot(static_cast<uint8_t>(slot), N::ReliableKind::PropSwitchState,
                                                              &p, sizeof(p))
                              : g_session->SendReliable(N::ReliableKind::PropSwitchState, &p, sizeof(p));
    UE_LOGI("prop_switch: HOST %ls eid %u%hs is %hs, level %u -- sent to %hs (ok=%d)", kKinds[kind].cls, p.eid,
            p.head ? " (its head)" : "", st.on ? "on" : "off", p.level, slot >= 0 ? "one slot" : "every client",
            ok ? 1 : 0);
    return ok;
}

// HOST: the watched body ended: the switch has landed.
void OnSwitchPost(const sg::Call& c) {
    const int kind = c.tag - kTagBase;
    if (kind < 0 || kind >= static_cast<int>(kKindCount) || !c.object || !IsHost()) return;
    State st;
    if (!ReadState(c.object, kind, st) || !Note(c.object, st)) return;
    if (SendState(c.object, kind, st, -1)) ++g_counts.landed;
}

// ---- the client's press ------------------------------------------------------------------------------------------

// A press asked and not yet answered: the state the copy will have once it is, so a second press before the answer asks
// for the next state and not the same one again.
struct Asked {
    ue_wrap::CachedObjRef ref;
    State st;
};
std::vector<Asked> g_asked;

Asked* FindAsked(void* obj) {
    for (Asked& a : g_asked)
        if (a.ref.Is(obj)) return &a;
    return nullptr;
}

void ClearAsked(void* obj) {
    for (size_t i = 0; i < g_asked.size(); ++i)
        if (g_asked[i].ref.Is(obj)) {
            g_asked.erase(g_asked.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}

void NoteAsked(void* obj, const State& st) {
    if (Asked* a = FindAsked(obj)) {
        a->st = st;
        return;
    }
    for (size_t i = 0; i < g_asked.size();)
        if (!g_asked[i].ref.Alive()) g_asked.erase(g_asked.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    if (g_asked.size() >= kMaxAsked) g_asked.erase(g_asked.begin());  // the oldest is long past its answer
    g_asked.emplace_back();
    g_asked.back().ref.Set(obj);
    g_asked.back().st = st;
}

// The press refused here and asked of the host: `want` is the state the player's press would have made. False when the
// press could not be asked (no element id for the copy yet, or the session refused it), which the caller says.
bool AskHost(void* obj, int kind, const State& want) {
    N::PropSwitchPayload p{};
    if (!Address(obj, kind, p)) return false;
    p.on = want.on ? 1 : 0;
    p.level = want.level;
    const bool ok = g_session->SendReliable(N::ReliableKind::PropSwitchIntent, &p, sizeof(p));
    if (ok) {
        ++g_counts.asked;
        NoteAsked(obj, want);
    }
    UE_LOGI("prop_switch: CLIENT %ls eid %u%hs pressed %hs, level %u -- asked of the host (ok=%d)", kKinds[kind].cls, p.eid,
            p.head ? " (its head)" : "", want.on ? "on" : "off", p.level, ok ? 1 : 0);
    return ok;
}

// The state a press made now would leave: from the copy, or from the last press not answered yet.
State BaseState(void* obj, const State& cur) {
    const Asked* a = FindAsked(obj);
    return a ? a->st : cur;
}

// CLIENT: a press of a switched prop's own verb, refused here. `step` presses the hot plate's level, not its switch.
sg::Verdict RefusePress(void* obj, int kind, bool step) {
    State cur;
    if (!ReadState(obj, kind, cur)) return sg::Verdict::Run;
    State want = BaseState(obj, cur);
    if (step) want.level = static_cast<uint8_t>((want.level + 1) % (kMaxLevel + 1));
    else want.on = kKinds[kind].offOnly ? false : !want.on;  // a silence press asks off, whatever the copy reads
    if (!AskHost(obj, kind, want)) {
        UE_LOGW("prop_switch: CLIENT a press of %ls %p could not be asked of the host -- it is refused here", kKinds[kind].cls,
                obj);
    }
    return sg::Verdict::Cancel;
}

// CLIENT: the player's verb entered a watched body. The action menu's number says which press it is; the right click and
// the head's toggle are the switch itself.
sg::Verdict OnPressPre(const sg::Call& c) {
    const int w = c.tag - kTagPress;
    if (w < 0 || w >= static_cast<int>(kPressCount) || !IsClient() || !c.object || c.object == g_applying)
        return sg::Verdict::Run;
    const int kind = KindOf(c.object);
    if (kind < 0 || kKinds[kind].gateAtSetFn) return sg::Verdict::Run;  // another class's action, or the beacon's open() below
    bool step = false;
    if (kPress[w].action) {
        const int32_t off = R::FindParamOffset(c.function, L"action");
        if (off < 0) return sg::Verdict::Run;
        const uint8_t action = *reinterpret_cast<const uint8_t*>(c.locals + off);
        if (action == kKinds[kind].levelAction && action != 0) step = true;
        else if (action != kKinds[kind].switchAction) return sg::Verdict::Run;
    }
    return RefusePress(c.object, kind, step);
}

// CLIENT: the smoke detector's once-a-second check for fire is the host's, whose fires are the shared ones.
sg::Verdict OnSmokeCheckPre(const sg::Call&) {
    if (!IsClient()) return sg::Verdict::Run;
    if (++g_counts.checkCancelled == 1)
        UE_LOGI("prop_switch: CLIENT the smoke detector's own fire check is cancelled (the host's fires are the shared ones)");
    return sg::Verdict::Cancel;
}

// CLIENT: the beacon's `open(condition)`: the press asks for the state it wants. The host's own state applied here, and the
// beacon's own restating of its field at its begin and its load, carry the state it holds and run.
sg::Verdict OnBeaconPre(const sg::Call& c) {
    if (!IsClient() || !c.object || c.object == g_applying) return sg::Verdict::Run;
    const int kind = KindOf(c.object);
    const int32_t off = kind >= 0 && kKinds[kind].setParam ? R::FindParamOffset(c.function, kKinds[kind].setParam) : -1;
    State cur;
    if (kind < 0 || off < 0 || !ReadState(c.object, kind, cur)) return sg::Verdict::Run;
    if (*reinterpret_cast<const bool*>(c.locals + off) == cur.on) return sg::Verdict::Run;  // restating what it holds
    State want = BaseState(c.object, cur);
    want.on = !want.on;
    if (!AskHost(c.object, kind, want))
        UE_LOGW("prop_switch: CLIENT a press of the beacon %p could not be asked of the host -- it is refused here", c.object);
    return sg::Verdict::Cancel;
}

// ---- the client's state ------------------------------------------------------------------------------------------

enum class Take : uint8_t { Done, NotHere, NotLanded };

// CLIENT: the host's state on this copy. NotHere: no copy of the prop to take it. NotLanded: the prop's own body ran and
// left the switch as it was (the beacon's `open` does nothing while its animation plays).
Take TakeState(const N::PropSwitchPayload& p) {
// CLIENT: the host's state on this copy.
// CLIENT: when this client's world was last ready. The host's states in the seconds after are its join's, which click
// nothing: a joiner hears no burst of switches it never saw pressed.
uint64_t g_readyAtMs = 0;
constexpr uint64_t kQuietAfterReadyMs = 5000;
bool TakeState(const N::PropSwitchPayload& p, bool live) {
    void* const obj = Resolve(p);
    const int kind = KindOf(obj);
    State cur;
    if (kind < 0 || !ReadState(obj, kind, cur)) return Take::NotHere;
    State want;
    want.on = p.on != 0;
    want.level = kKinds[kind].level ? p.level : 0;
    ClearAsked(obj);
    if (cur == want) return Take::Done;
    g_applying = obj;
    const bool ran = Apply(obj, kind, want);
    g_applying = nullptr;
    State after;
    const bool landed = ReadState(obj, kind, after) && after == want;
    UE_LOGI("prop_switch: CLIENT %ls eid %u%hs is %hs, level %u, as the host's (ran=%d, landed=%d)", kKinds[kind].cls, p.eid,
            p.head ? " (its head)" : "", want.on ? "on" : "off", want.level, ran ? 1 : 0, landed ? 1 : 0);
    return landed ? Take::Done : Take::NotLanded;
    if (ran && live && cur.on != want.on && ::GetTickCount64() - g_readyAtMs >= kQuietAfterReadyMs) PlayClick(obj, kind);
    UE_LOGI("prop_switch: CLIENT %ls eid %u%hs is %hs, level %u, as the host's (ran=%d)", kKinds[kind].cls, p.eid,
            p.head ? " (its head)" : "", want.on ? "on" : "off", want.level, ran ? 1 : 0);
    return true;
}

// A state waits by prop, the newest: a copy not bound yet, a tripod whose head is not made yet, a body that did nothing.
struct Held {
    N::PropSwitchPayload p;
    bool retry = false;  // offered again by Tick: nothing announces the head's making or the animation's end
};
std::map<uint64_t, Held> g_held;

uint64_t HeldKey(uint32_t eid, uint8_t head) { return (static_cast<uint64_t>(eid) << 1) | (head ? 1u : 0u); }

void Hold(const N::PropSwitchPayload& p, Take why) {
    const uint64_t key = HeldKey(p.eid, p.head);
    auto it = g_held.find(key);
    if (it == g_held.end() && g_held.size() >= kMaxHeld) {
        ++g_counts.heldDropped;
        const uint64_t now = N::NowMs();
        if (now >= g_heldDropSayMs) {
            g_heldDropSayMs = now + kRefusalSayMs;
            UE_LOGW("prop_switch: CLIENT %zu states are held for copies not bound -- eid %u's is dropped (#%u this session)",
                    kMaxHeld, p.eid, g_counts.heldDropped);
        }
        return;
    }
    Held& h = g_held[key];
    h.p = p;
    h.retry = p.head != 0 || why == Take::NotLanded;
}

template <class F>
void ForEachSwitched(F&& fn) {
    RefreshBases();
    struct Walk { std::vector<void*> classes; } walk;
    OI::ForEachClass([](void* ctx, void* cls, void*) {
        Walk& w = *static_cast<Walk*>(ctx);
        for (void* b : g_bases)
            if (b && R::IsDescendantOfAny(cls, &b, 1)) {
                w.classes.push_back(cls);
                return;
            }
    }, &walk);
    std::vector<void*> found;
    for (void* cls : walk.classes)
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (obj && R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &found);
    for (void* o : found) fn(o);
}

// ---- the host's judge -------------------------------------------------------------------------------------------

enum class Why : uint8_t { Dead, QueueFull, NoProp, NotSwitched, OutOfReach, NoTarget, DevRefuse, NotRun, OffOnly };

const char* WhyName(Why w) {
    switch (w) {
    case Why::Dead:        return "the sender is dead";
    case Why::QueueFull:   return "the sender's queue is full";
    case Why::NoProp:      return "no live prop answers to the element id";
    case Why::NotSwitched: return "the prop is no switched prop";
    case Why::OutOfReach:  return "the prop is out of the sender's reach";
    case Why::NoTarget:    return "the prop's place does not read, so its reach cannot be measured";
    case Why::DevRefuse:   return "prop_switch_host_refuse";
    case Why::NotRun:      return "the prop's own body left its switch as it was";
    case Why::OffOnly:     return "the prop is sounded by the host's own check alone, and a client may only ask it off";
    }
    return "?";
}

// One sender: its queued asks with their bucket, and the latches that clear with its occupant.
struct Slot {
    N::IntentQueue<N::PropSwitchPayload> queue;
    uint64_t nextSayMs = 0;  // a refusal is said once per kRefusalSayMs
    bool     waitSaid = false;  // a wait for the body, said once a streak
};
coop::roster_ledger::PerSlotState<Slot> g_slots;

// The host's state, sent to the asker alone: its copy takes it, which puts a refused press back.
void Answer(void* obj, int kind, uint8_t slot) {
    State cur;
    if (kind >= 0 && ReadState(obj, kind, cur) && SendState(obj, kind, cur, slot)) ++g_counts.answered;
}

// A refusal: counted and said once per slot per kRefusalSayMs. The asker is answered with the host's state wherever the
// prop resolves, for whatever the reason: its copy is the one thing the refusal leaves wrong. It also hears use_deny for
// the reasons it could not foresee (OutOfReach, NoTarget, OffOnly, DevRefuse, NotRun) and for none of Dead, QueueFull,
// NoProp and NotSwitched, which a flood, a death or a stale copy explain.
void RefuseAsk(uint8_t slot, const N::PropSwitchPayload& p, Why why) {
    ++g_counts.refused;
    Slot& sl = g_slots[slot];
    const uint64_t now = N::NowMs();
    if (now >= sl.nextSayMs) {
        sl.nextSayMs = now + kRefusalSayMs;
        UE_LOGW("prop_switch: HOST slot %u's switch of eid %u%hs refused -- %s (#%u this session)",
                static_cast<unsigned>(slot), p.eid, p.head ? " (its head)" : "", WhyName(why), g_counts.refused);
    }
    void* const obj = Resolve(p);
    Answer(obj, KindOf(obj), slot);
    if (why == Why::OutOfReach || why == Why::NoTarget || why == Why::OffOnly || why == Why::DevRefuse || why == Why::NotRun)
        RF::Deny(*g_session, slot);
}

// False keeps the ask at its sender's queue head: the host has no body for the sender yet (no puppet, or its first pose has
// not arrived), so its reach cannot be measured, and the ask waits for the body rather than being lost. Everything else is
// run or refused, and consumed.
bool Execute(N::Session& s, uint8_t slot, const N::PropSwitchPayload& p) {
    if (coop::players::Registry::Get().LifeOf(slot) == coop::players::PuppetLife::Dead) {
        RefuseAsk(slot, p, Why::Dead);
        return true;
    }
    const EL::IntentSubject subject = EL::IntentTarget::ForClientIntent(s, slot, kReachUU)
                                          .Resolve(static_cast<EL::ElementId>(p.eid), EL::ElementType::Prop);
    if (subject.outcome == EL::IntentOutcome::NoBody) {
        Slot& sl = g_slots[slot];
        if (!sl.waitSaid) {
            sl.waitSaid = true;
            UE_LOGI("prop_switch: HOST slot %u's switches wait: the host has no body for it yet", static_cast<unsigned>(slot));
        }
        return false;
    }
    if (subject.outcome == EL::IntentOutcome::NoRow || subject.outcome == EL::IntentOutcome::StaleDead ||
        subject.outcome == EL::IntentOutcome::WrongType) {
        RefuseAsk(slot, p, Why::NoProp);
        return true;
    }
    void* const obj = Switched(subject.actor, p.head != 0);
    const int kind = KindOf(obj);
    State cur;
    if (kind < 0 || !ReadState(obj, kind, cur)) {
        RefuseAsk(slot, p, Why::NotSwitched);
        return true;
    }
    if (!subject && !(ReachOff() && subject.outcome == EL::IntentOutcome::OutOfReach)) {
        RefuseAsk(slot, p, subject.outcome == EL::IntentOutcome::NoTarget ? Why::NoTarget : Why::OutOfReach);
        return true;
    }
    if (HostRefuseOn()) {
        RefuseAsk(slot, p, Why::DevRefuse);
        return true;
    }
    State want;
    want.on = p.on != 0;
    want.level = kKinds[kind].level && p.level <= kMaxLevel ? p.level : cur.level;
    if (kKinds[kind].offOnly && want.on && !cur.on && !OffOnlyOff()) {
        RefuseAsk(slot, p, Why::OffOnly);
        return true;
    }
    if (cur == want) {
        Answer(obj, kind, slot);  // nothing to change: the asker's copy takes the host's
        return true;
    }
    Apply(obj, kind, want);  // the body's end is watched: its state goes to every client
    State after;
    if (!ReadState(obj, kind, after) || !(after == want)) {
        ++g_counts.unlanded;
        RefuseAsk(slot, p, Why::NotRun);
        return true;
    }
    ++g_counts.taken;
    UE_LOGI("prop_switch: HOST slot %u switched %ls eid %u%hs %hs, level %u", static_cast<unsigned>(slot), kKinds[kind].cls,
            p.eid, p.head ? " (its head)" : "", want.on ? "on" : "off", want.level);
    return true;
}

void SettleWatches() {
    if (!g_watched || g_settled) return;
    sg::ResolvePendingNames();
    for (size_t i = 0; i < kKindCount; ++i)
        if (!sg::NameWatchSettled(*kKinds[i].row, kTagBase + static_cast<int>(i))) return;
    for (size_t i = 0; i < kPressCount; ++i)
        if (!sg::NameWatchSettled(*kPress[i].row, kTagPress + static_cast<int>(i))) return;
    if (!sg::NameWatchSettled(kRowSmokeCheck, kTagSmokeCheck)) return;
    g_settled = true;
    if (!sg::NameWatchLive(kRowSmokeCheck, kTagSmokeCheck))
        UE_LOGE("prop_switch: the watch on the smoke detector's check is dead -- a client sounds its own alarm");
    int live = 0;
    for (size_t i = 0; i < kKindCount; ++i) {
        if (sg::NameWatchLive(*kKinds[i].row, kTagBase + static_cast<int>(i))) ++live;
        else UE_LOGE("prop_switch: the watch on %ls is dead -- its switch is each machine's own", kKinds[i].cls);
    }
    int pressLive = 0;
    for (size_t i = 0; i < kPressCount; ++i) {
        if (sg::NameWatchLive(*kPress[i].row, kTagPress + static_cast<int>(i))) ++pressLive;
        else UE_LOGE("prop_switch: the press watch on %ls is dead -- that press runs on a client's copy alone", kPress[i].row->Name());
    }
    UE_LOGI("prop_switch: %d of %zu switch watches and %d of %zu press watches are live (lamps, wall lights, spotlight, hot "
            "plate, beacon, smoke alarm)", live, kKindCount, pressLive, kPressCount);
}

// CLIENT: the states a body did not take, or a head not made, offered again.
void RetryHeld() {
    if (g_held.empty() || !IsClient()) return;
    const uint64_t now = N::NowMs();
    if (now < g_nextRetryMs) return;
    g_nextRetryMs = now + kRetryMs;
    for (auto it = g_held.begin(); it != g_held.end();) {
        if (!it->second.retry || TakeState(it->second.p) != Take::Done) ++it;
        else it = g_held.erase(it);
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    // The switch bit rides these classes' save records too, at bools[1][0] (each class's getData, loadData): the lane owns
    // it, so a client's record intent never writes it on the host. The rest of each record (the desk lamp's neck aim, the
    // tripod's angle) stays the record lane's, and the hot plate's record carries no switch.
    for (const wchar_t* cls : kRecordCarriers)
        coop::prop_record_claims::DeclareFieldsOwnedElsewhere(cls, {{ue_wrap::save_record::RecordGroup::Bools, 1, 0, 1}});
    if (!sg::WatchName(kRowSmokeCheck, kTagSmokeCheck, &OnSmokeCheckPre, nullptr))
        UE_LOGE("prop_switch: the watch on the smoke detector's check was refused -- a client sounds its own alarm");
    for (size_t i = 0; i < kKindCount; ++i)
        if (!sg::WatchName(*kKinds[i].row, kTagBase + static_cast<int>(i), kKinds[i].gateAtSetFn ? &OnBeaconPre : nullptr,
                           &OnSwitchPost))
            UE_LOGE("prop_switch: the watch on %ls was refused -- its switch is each machine's own", kKinds[i].cls);
    for (size_t i = 0; i < kPressCount; ++i)
        if (!sg::WatchName(*kPress[i].row, kTagPress + static_cast<int>(i), &OnPressPre, nullptr))
            UE_LOGE("prop_switch: the press watch on %ls was refused -- that press runs on a client's copy alone",
                    kPress[i].row->Name());
}

void Tick() {
    SettleWatches();
    RetryHeld();
    if (!IsHost()) return;
    for (uint8_t slot = 1; slot < N::kMaxPeers; ++slot) {
        Slot& sl = g_slots[slot];
        sl.queue.Serve(kBudget, N::NowMs, [&](const N::PropSwitchPayload& p) {
            if (!Execute(*g_session, slot, p)) return N::Served::Wait;  // a wait runs nothing: no token spent
            sl.waitSaid = false;  // a consumed ask ends the wait's streak
            return N::Served::Done;
        });
    }
}

void SendJoinSnapshotForSlot(int slot) {
    if (!IsHost() || slot <= 0) return;
    if (SnapshotOff()) {
        UE_LOGI("prop_switch: HOST prop_switch_snapshot_off -- no switch is sent to joining slot %d", slot);
        return;
    }
    uint32_t sent = 0;
    ForEachSwitched([slot, &sent](void* obj) {
        const int kind = KindOf(obj);
        State st;
        if (ReadState(obj, kind, st) && SendState(obj, kind, st, slot)) ++sent;
    });
    g_counts.snapshot += sent;
    UE_LOGI("prop_switch: HOST sent %u switches to joining slot %d", sent, slot);
}

void OnIntent(int senderSlot, const N::PropSwitchPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    N::PropSwitchPayload copy = p;
    if (!g_slots[senderSlot].queue.Push(std::move(copy), kMaxPending)) RefuseAsk(static_cast<uint8_t>(senderSlot), p, Why::QueueFull);
    void* const obj = Resolve(p);
    const int kind = KindOf(obj);
    State cur;
    if (kind < 0 || !ReadState(obj, kind, cur)) {
        UE_LOGW("prop_switch: HOST slot %d asked to switch eid %u%hs, which is no switched prop here -- refused", senderSlot,
                p.eid, p.head ? " (its head)" : "");
        return;
    }
    const uint64_t now = ::GetTickCount64();
    if (now - g_windowAt[senderSlot] >= kWindowMs) {
        g_windowAt[senderSlot] = now;
        g_windowAsks[senderSlot] = 0;
    }
    if (++g_windowAsks[senderSlot] > kWindowAsks) {
        UE_LOGW("prop_switch: HOST slot %d's ask of eid %u refused: past %d asks in %llu ms", senderSlot, p.eid,
                kWindowAsks, static_cast<unsigned long long>(kWindowMs));
        SendState(obj, kind, cur, senderSlot);  // the asker's copy takes the host's
        return;
    }
    State want;
    want.on = p.on != 0;
    want.level = kKinds[kind].level && p.level <= kMaxLevel ? p.level : cur.level;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(senderSlot));
    void* const body = rp ? rp->actor() : nullptr;
    ue_wrap::FVector bodyAt{}, at{};
    const bool reach = body && E::TryGetActorLocation(body, bodyAt) && E::TryGetActorLocation(obj, at) &&
                       (bodyAt.X - at.X) * (bodyAt.X - at.X) + (bodyAt.Y - at.Y) * (bodyAt.Y - at.Y) +
                               (bodyAt.Z - at.Z) * (bodyAt.Z - at.Z) <= kReachCm * kReachCm;
    if (!reach || cur == want) {
        if (!reach)
            UE_LOGW("prop_switch: HOST slot %d's switch of %ls eid %u refused: its body is not within %.0f m", senderSlot,
                    kKinds[kind].cls, p.eid, kReachCm / 100.f);
        SendState(obj, kind, cur, senderSlot);  // the asker's copy takes the host's
        return;
    }
    const bool ran = Apply(obj, kind, want);  // the body's end is watched: its state goes to every client
    if (ran && cur.on != want.on) PlayClick(obj, kind);
    UE_LOGI("prop_switch: HOST slot %d switched %ls eid %u%hs %hs, level %u (ran=%d)", senderSlot, kKinds[kind].cls,
            p.eid, p.head ? " (its head)" : "", want.on ? "on" : "off", want.level, ran ? 1 : 0);
}

void OnState(const N::PropSwitchPayload& p) {
    if (!IsClient()) return;
    ++g_counts.received;
    g_counts.lastEid = p.eid;
    const Take r = TakeState(p);
    if (r == Take::Done) {
        g_held.erase(HeldKey(p.eid, p.head));  // a state taken is newer than any held for the prop
    if (!IsClient() || TakeState(p, /*live=*/true)) return;
    for (N::PropSwitchPayload& h : g_held)
        if (h.eid == p.eid && h.head == p.head) {
            h = p;
            return;
        }
    if (g_held.size() >= kMaxHeld) {
        if (!g_heldFullSaid) {
            g_heldFullSaid = true;
            UE_LOGW("prop_switch: CLIENT %zu states are held for copies not bound -- eid %u's is dropped", kMaxHeld, p.eid);
        }
        return;
    }
    Hold(p, r);
}

void OnBound(uint32_t eid, void* actor) {
    if (!IsClient() || !actor) return;
    for (const uint8_t head : {uint8_t{0}, uint8_t{1}}) {
        const auto it = g_held.find(HeldKey(eid, head));
        if (it == g_held.end()) continue;
        const N::PropSwitchPayload h = it->second.p;
        if (TakeState(h) == Take::Done) g_held.erase(HeldKey(eid, head));
    // The copy's state at its bind is its baseline, so its first press is a change: a hot plate or desk lamp runs no
    // `upd` before it is pressed. A tripod's head is the switched prop, not the tripod.
    void* target = actor;
    int kind = KindOf(actor);
    if (kind < 0 && g_tripodBase && R::IsDescendantOfAny(R::ClassOf(actor), &g_tripodBase, 1)) {
        static R::InstanceOffset s_head(L"lighhead");
        target = ObjectAt(actor, s_head);
        kind = KindOf(target);
    }
    State st;
    if (kind >= 0 && !FindSeen(target) && ReadState(target, kind, st)) Note(target, st);
    for (size_t i = 0; i < g_held.size();) {
        if (g_held[i].eid != eid) {
            ++i;
            continue;
        }
        const N::PropSwitchPayload h = g_held[i];
        g_held.erase(g_held.begin() + static_cast<std::ptrdiff_t>(i));
        TakeState(h, /*live=*/false);
    }
}

void OnClientWorldReady() {
    g_readyAtMs = ::GetTickCount64();
    g_held.clear();
    g_asked.clear();
    g_seen.clear();
    g_seenFullSaid = false;
}

void OnDisconnect() {
    OnClientWorldReady();
    g_counts = Counts{};
}

Counts Read() {
    Counts c = g_counts;
    c.held = static_cast<uint32_t>(g_held.size());
    return c;
}

}  // namespace coop::prop_switch_sync
