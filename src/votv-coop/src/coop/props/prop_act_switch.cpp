// coop/props/prop_act_switch.cpp -- the switches (family 14 of prop_act's registry): the host runs the press, every peer's copy
// takes the result.
//
// 0.9.0n. The desk lamp, floor lamp, wall lights and hot plate flip `active` in their actionOptionIndex (the lamps also in
// playerHandUse_RMB, the wall light in wirePass) and run `upd`; the hot plate's action 8 is its switch and its action 5 steps
// its `power` (0..4). The spotlight head flips `active` in toggleLight, which its action, its right click and its tripod's
// "use" end in; the tripod (prop_spotlight_C) holds the head as its child actor `lighhead`. The beacon sets `isActive` in
// `open`; the arir lamp's action 4 flips `opened`, its `open` plays the timeline and its `inst` snaps it. The oil lamp's action 4
// flips `active` while its `fuel` lasts and runs `upd`; the blinking lamp, of its class, is left to its own timer. prop_smokeDetec_C sets `isActive` from `alarm`'s `activate`: its
// once-a-second timer runs `check`, which sounds it when `checkFire` finds a fire in its sphere, and its action 5 silences it; a
// client's own `check` is cancelled, the host's fires being the shared ones. A client's press is cancelled where it enters and
// asked of the host as the state it wants (Family::wanted: a second press before the answer asks for the state past the first),
// as MTA's server judges a client's change and sends the value back (CGame.cpp:2715-2790, Packet_CustomData). The host runs the
// prop's own body on its copy; the body's POST tells the state engine, whose message (coop/props/prop_act_state) puts the state
// on every peer's copy through `WriteBytes` below and into a joiner's snapshot (MTA: CEntityAddPacket.cpp:178).

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_record_sync.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_switch.h"
#include "coop/props/prop_record_claims.h"
#include "coop/props/prop_sound.h"
#include "coop/session/world_load_episode.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace coop::prop_act_switch {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;
namespace EL = coop::element;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
using coop::prop_act_host::Tally;

// The bodies whose end is the switch having landed on the host's copy.
UE_FACT_FN(kRowDesk, "prop_act_switch", L"prop_deskLamp_C", L"upd", Declared);
UE_FACT_FN(kRowFloor, "prop_act_switch", L"prop_floorlamp_C", L"upd", Declared);
UE_FACT_FN(kRowWall, "prop_act_switch", L"prop_lightIntWall1_C", L"upd", Declared);
UE_FACT_FN(kRowSpot, "prop_act_switch", L"prop_spotlightHead_C", L"upd", Declared);
UE_FACT_FN(kRowPad, "prop_act_switch", L"prop_cookingPad_C", L"upd", Declared);
UE_FACT_FN(kRowBeacon, "prop_act_switch", L"prop_beacon_C", L"Open", Declared);
UE_FACT_FN(kRowSmoke, "prop_act_switch", L"prop_smokeDetec_C", L"alarm", Declared);
UE_FACT_FN(kRowOilLamp, "prop_act_switch", L"prop_lamp_C", L"upd", Declared);
UE_FACT_FN(kRowSmokeCheck, "prop_act_switch", L"prop_smokeDetec_C", L"check", Declared);
UE_FACT_FN(kRowLamp, "prop_act_switch", L"prop_arirLamp_C", L"open", Declared);
// The tripod's head is made in initSpotlight: until it is, a state for the tripod has no head to land on.
UE_FACT_FN(kRowInit, "prop_act_switch", L"prop_spotlight_C", L"initSpotlight", Declared);
// The presses' entries, watched where the player's verb enters: the action menu's function by name (every class's, so the
// callback gates on the switched classes first), the lamps' right click, and the spotlight head's own toggle, which its
// action, its right click and its tripod's "use" all end in.
UE_FACT_FN(kRowAction, "prop_act_switch", nullptr, L"actionOptionIndex", AnyClass);
UE_FACT_FN(kRowDeskRmb, "prop_act_switch", L"prop_deskLamp_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowFloorRmb, "prop_act_switch", L"prop_floorlamp_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowToggle, "prop_act_switch", L"prop_spotlightHead_C", L"toggleLight", Declared);
// A held TV remote's left click writes the prop it is linked to (its `objectKey`), which the host's judge reads off the record of
// the sender's hand (Family::remoteReach).
UE_FACT_FN(kRowRemoteLink, "prop_act_switch", L"prop_tvremote_C", L"playerHandUse_LMB", Declared);

struct Kind {
    const wchar_t* cls;
    const wchar_t* field;  // the switch
    const wchar_t* setFn;  // set through this function's bool `setParam`; null: the field written, then `upd` run
    const wchar_t* setParam;
    bool gateAtSetFn;      // the press is cancelled at `setFn`'s own pre (the beacon's `open`), not at the action menu
    bool level;            // carries the hot plate's heat level, its int `power`
    uint8_t switchAction;  // the action menu's number that flips the switch (0: none; a `gateAtSetFn` kind is gated there)
    uint8_t levelAction;   // and the one that steps the level (0: none)
    bool offOnly;          // a client may ask it off, never on (the smoke alarm: the host's fires sound it)
    bool click;            // the press plays `lightswitch` at the prop, which an apply of the field does not (the desk lamp, the
                           // hot plate, the smoke alarm and the arir lamp have none; the beacon's `open` plays its own)
    // The body that shows a field written on a copy (a kind with no `setFn`): `applyFn` for a live state, `joinFn` for a joiner's
    // snapshot, which plays no transition. The lamp's `open` plays its timeline toward `opened` and its `inst` snaps it there.
    const wchar_t* applyFn = L"upd";
    const wchar_t* joinFn = L"upd";
    const wchar_t* fuel = nullptr;   // a float the switch needs above zero to go on (the oil lamp's `fuel`); null: none
};
const Kind kKinds[] = {
    {L"prop_deskLamp_C", L"active", nullptr, nullptr, false, false, 5, 0, false, false},
    {L"prop_floorlamp_C", L"active", nullptr, nullptr, false, false, 4, 0, false, true},
    {L"prop_lightIntWall1_C", L"active", nullptr, nullptr, false, false, 4, 0, false, true},
    {L"prop_spotlightHead_C", L"active", nullptr, nullptr, false, false, 4, 0, false, true},
    {L"prop_cookingPad_C", L"active", nullptr, nullptr, false, true, 8, 5, false, false},
    {L"prop_beacon_C", L"isActive", L"Open", L"condition", true, false, 0, 0, false, false},
    {L"prop_smokeDetec_C", L"isActive", L"alarm", L"activate", false, false, 5, 0, true, false},
    {L"prop_arirLamp_C", L"opened", nullptr, nullptr, false, false, 4, 0, false, false, L"open", L"inst"},
    {L"prop_lamp_C", L"active", nullptr, nullptr, false, false, 4, 0, false, false, L"upd", L"upd", L"fuel"},
};
constexpr size_t kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
constexpr int kSpotKind = 3, kBeaconKind = 5, kOilLampKind = 8;
constexpr const wchar_t* kTripodClass = L"prop_spotlight_C";
// Of the oil lamp's class, and no switch: its own quarter-second timer flips `active` at random and runs `upd`, so each copy
// blinks by itself.
constexpr const wchar_t* kBlinkerClass = L"prop_lamp_blinker_C";

// The classes of the state (their descendants follow): every switched class and the spotlight's tripod, whose head is the
// switched prop of its own element id. The classes whose save record carries the switch at bools[1][0]: the head's own record,
// the tripod's (its head's `active`).
constexpr const wchar_t* kClasses[] = {L"prop_deskLamp_C", L"prop_floorlamp_C", L"prop_lightIntWall1_C", L"prop_spotlightHead_C",
                                       L"prop_spotlight_C", L"prop_cookingPad_C", L"prop_beacon_C", L"prop_smokeDetec_C", L"prop_arirLamp_C",
                                       L"prop_lamp_C", nullptr};
constexpr const wchar_t* kRecordCarriers[] = {L"prop_deskLamp_C", L"prop_floorlamp_C", L"prop_lightIntWall1_C",
                                              L"prop_spotlightHead_C", L"prop_spotlight_C", L"prop_beacon_C", L"prop_arirLamp_C"};

constexpr int kTagBase = 0x50415300;      // 'PAS' + the kind's index
constexpr int kTagPress = 0x50415380;     // the action menu's watch; the right clicks and the toggle follow it
constexpr int kTagSmokeCheck = 0x50415390;
constexpr int kTagInit = 0x50415391;
constexpr int kTagRemoteLink = 0x50415392;
constexpr int kMaxLevel = 4;              // the hot plate steps its level modulo 5
constexpr size_t kStateLen = 2;           // the state's bytes: on, level
constexpr uint64_t kRecheckMs = 250;
constexpr uint8_t kRecheckTries = 20;     // five seconds, for one beacon
constexpr size_t kMaxRechecks = 16;       // the beacons offered a state again at once

constexpr const char* kBodyDead = "a switch lands on the host's copy and no client is told, and a joiner's copy keeps its class default";
constexpr const char* kBeaconDead = "a client's beacon press runs on its own copy unasked, and the host's beacon state is told to nobody";
constexpr const char* kPressDead = "a press of a light or the hot plate runs on a client's copy alone, unasked";
constexpr const char* kRemoteDead = "a client's new TV remote link is not sent, so the host judges its presses by the old one";
constexpr const char* kSmokeCheckDead = "a client's smoke detector senses a fire of its own and sounds the alarm on its machine";
constexpr const char* kInitDead = "a spotlight's state is held for a tripod whose head is made and nothing writes it";

bool g_retrying = false;      // CLIENT: the state being written was held and is offered again, which clicks nothing and arms nothing
void* g_applying = nullptr;   // CLIENT: the prop a host's state is being applied to; its own `open` asks nothing
Counts g_counts;
bool g_checkSaid = false;
bool g_noEidSaid = false;
bool g_recheckFullSaid = false;

// A beacon that took no live state is offered it again, each with its own tries (below).
struct Recheck {
    ue_wrap::CachedObjRef ref;
    uint64_t nextMs = 0;
    uint8_t left = 0;
};
std::vector<Recheck> g_rechecks;

// The drill's reds (developer knobs, off): the host refuses every ask; the host sounds an offOnly kind (the smoke alarm) for a
// client's ask. The click drill's: no click is played; a state taken as a joiner's, or in the join's reconcile window, clicks too.
bool HostRefuseOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_host_refuse);
    return s;
}
bool OffOnlyOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::switch_offonly_off);
    return s;
}
bool ClickOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_click_off);
    return s;
}
bool ToggleCopyBase() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_toggle_copy_base);
    return s;
}
bool LevelNoClamp() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_level_noclamp);
    return s;
}
// The oil lamp's red (config_registry_rows_dev_switch.inc), on a client: the lamp is no switch of the family, so its press runs
// on the copy alone, unasked.
bool OilLampOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_oil_lamp_off);
    return s;
}
bool ClickInJoin() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_switch_click_in_join);
    return s;
}

N::Session* Linked() { return RQ::internal::LinkedSession(); }

// Each kind's class and the tripod's, asked again when the class set moves.
void* g_bases[kKindCount + 1] = {};
void* g_blinker = nullptr;
void RefreshBases() {
    static uint64_t s_set = ~0ull, s_unlist = ~0ull;
    const uint64_t set = OI::ClassSetVersion(), unlist = OI::ClassUnlistVersion();
    if (set == s_set && unlist == s_unlist) return;
    s_set = set;
    s_unlist = unlist;
    for (size_t i = 0; i < kKindCount; ++i) g_bases[i] = OI::ClassByName(kKinds[i].cls);
    g_bases[kKindCount] = OI::ClassByName(kTripodClass);
    g_blinker = OI::ClassByName(kBlinkerClass);
}

// The kind of a live switched prop (a head, not a tripod), or -1 for one that is none.
int KindOf(void* obj) {
    if (!obj || !R::IsLive(obj)) return -1;
    RefreshBases();
    void* const cls = R::ClassOf(obj);
    if (g_blinker && R::IsDescendantOfAny(cls, &g_blinker, 1)) return -1;
    for (size_t i = 0; i < kKindCount; ++i)
        if (g_bases[i] && R::IsDescendantOfAny(cls, &g_bases[i], 1))
            return static_cast<int>(i) == kOilLampKind && OilLampOff() ? -1 : static_cast<int>(i);
    return -1;
}

// Whether the kind's fuel lets it go on: true for a kind with none; false for one whose fuel reads zero or does not read.
bool Fueled(void* obj, int kind) {
    if (!kKinds[kind].fuel) return true;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), kKinds[kind].fuel);
    return off >= 0 && *reinterpret_cast<const float*>(static_cast<const char*>(obj) + off) > 0.f;
}

bool IsTripod(void* obj) {
    if (!obj || !R::IsLive(obj)) return false;
    RefreshBases();
    return g_bases[kKindCount] && R::IsDescendantOfAny(R::ClassOf(obj), &g_bases[kKindCount], 1);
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

// A pressed prop's target: the prop that holds the element id. A spotlight head with none is its tripod's child, and the tripod
// is the target; null for a prop with no element id yet.
void* TargetOf(void* pressed) {
    if (!pressed) return nullptr;
    if (EidOf(pressed)) return pressed;
    if (KindOf(pressed) != kSpotKind) return nullptr;
    static R::InstanceOffset s_tripod(L"tripod");
    void* const tripod = ObjectAt(pressed, s_tripod);
    return tripod && EidOf(tripod) ? tripod : nullptr;
}

// The switched prop a target stands for: the target, or for a tripod its head.
void* SwitchedOf(void* target) {
    if (!IsTripod(target)) return target;
    static R::InstanceOffset s_head(L"lighhead");
    return ObjectAt(target, s_head);
}

// The state set on this copy through the prop's own body: `open(condition)`, or the fields written and the kind's `applyFn` run
// (its `joinFn` for a joiner's snapshot: `upd` for the lights, the lamp's `open` and `inst`). True when
// the body ran; whether it changed anything is the caller's to read back, as the beacon's `open` does nothing while its
// animation plays.
bool Apply(void* obj, int kind, const State& st, bool join) {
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
    void* const show = R::FindDispatchFunctionCached(cls, join ? kKinds[kind].joinFn : kKinds[kind].applyFn);
    return show && R::CallFunction(obj, show, nullptr);
}

// The click of a press another player made, played here at the prop as the presser's machine played it: an apply of the
// field runs `upd`, which plays nothing. Only a kind the game's own action clicks.
void ClickFor(void* obj, int kind) {
    if (ClickOff() || !kKinds[kind].click) return;
    if (coop::prop_sound::PlaySwitchClick(obj)) ++g_counts.clicks;
}

// ---- the state ----

bool ReadBytes(void* prop, uint8_t* buf, uint8_t& len) {
    void* const obj = SwitchedOf(prop);
    const int kind = KindOf(obj);
    State st;
    if (!ReadState(obj, kind, st)) return false;
    buf[0] = st.on ? 1 : 0;
    buf[1] = st.level;
    len = static_cast<uint8_t>(kStateLen);
    return true;
}

bool ValidBytes(const uint8_t* buf, uint8_t len) { return len == kStateLen && buf[0] <= 1 && buf[1] <= kMaxLevel; }

// A beacon that did not take a LIVE state is offered it again by Tick. Its `open` does nothing while its animation plays, and the
// animation announces no end: `animat` is read at the top of the BP's `open` (prop_beacon.cpp:38 of the BP dump) and nothing in the
// BP or its AnimBP writes it, so no seam exists to retry at, and the beacon's next `open` is the one other event. Each beacon has
// kRecheckTries rounds, armed only by a live write and never by a retry's own miss; then the held state waits for that next
// `open` or the bind. At most kMaxRechecks beacons are offered at once.
void ArmRecheck(void* prop) {
    const uint64_t at = N::NowMs() + kRecheckMs;
    for (Recheck& r : g_rechecks)
        if (r.ref.Is(prop)) {
            r.nextMs = at;
            r.left = kRecheckTries;
            return;
        }
    if (g_rechecks.size() >= kMaxRechecks) {
        if (!g_recheckFullSaid) {
            g_recheckFullSaid = true;
            UE_LOGW("prop_act_switch: CLIENT %zu beacons are offered the host's state again -- a beacon past them waits for its next "
                    "open or its bind", kMaxRechecks);
        }
        return;
    }
    g_rechecks.emplace_back();
    g_rechecks.back().ref.Set(prop);
    g_rechecks.back().nextMs = at;
    g_rechecks.back().left = kRecheckTries;
}

void DisarmRecheck(void* prop) {
    for (size_t i = 0; i < g_rechecks.size(); ++i)
        if (g_rechecks[i].ref.Is(prop)) {
            g_rechecks.erase(g_rechecks.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}


// CLIENT: the host's state onto this copy. False when it did not land: the tripod's head is not made yet, or the body ran and
// left the switch as it was. `join` is a joiner's snapshot, which plays no click, as does a state taken while the join's
// reconcile window is up (the host's snapshot rides inside it) and one offered again: a joiner hears no burst of switches it never
// saw pressed.
bool WriteBytes(void* prop, const uint8_t* buf, uint8_t len, bool join) {
    if (len != kStateLen) return false;
    void* const obj = SwitchedOf(prop);
    const int kind = KindOf(obj);
    State cur;
    if (!ReadState(obj, kind, cur)) return false;
    State want;
    want.on = buf[0] != 0;
    want.level = kKinds[kind].level ? buf[1] : 0;
    if (cur == want) {
        DisarmRecheck(prop);
        return true;
    }
    g_applying = obj;
    const bool ran = Apply(obj, kind, want, join);
    g_applying = nullptr;
    State after;
    const bool landed = ReadState(obj, kind, after) && after == want;
    if (landed && cur.on != want.on && !g_retrying && ((!join && !coop::world_load_episode::InReconcileWindow()) || ClickInJoin()))
        ClickFor(obj, kind);
    if (kind == kBeaconKind) {
        if (landed) DisarmRecheck(prop);
        else if (!g_retrying) ArmRecheck(prop);   // a retry's own miss arms nothing: its tries are the live write's
    }
    if (!g_retrying)   // a retry of a beacon that will not take it would be four lines a second
        UE_LOGI("prop_act_switch: CLIENT %ls eid %u is %hs, level %u, as the host's (ran=%d, landed=%d, join=%d)", kKinds[kind].cls,
                EidOf(prop), want.on ? "on" : "off", want.level, ran ? 1 : 0, landed ? 1 : 0, join ? 1 : 0);
    return landed;
}

// ---- the client's half ----

// The state a press made now would leave: from the copy, or from the newest press not answered yet.
State BaseState(uint32_t eid, const State& cur) {
    const RQ::Pending* const pending = RQ::NewestWanted(static_cast<uint8_t>(N::PropActFamily::Switch), eid);
    if (!pending || ToggleCopyBase()) return cur;   // the red bases each press on the copy, which the first press has not changed
    State s;
    s.on = pending->verb[0] != 0;
    s.level = static_cast<uint8_t>(pending->verb[1]);
    return s;
}

// The press cancelled here and asked of the host: `want` is the state the player's press would have made.
void AskHost(void* target, uint32_t eid, int kind, const State& want) {
    RQ::Pending p;
    p.eid = eid;
    p.row = RQ::kFamily;
    p.target.Set(target);
    p.verb[0] = want.on ? 1 : 0;
    p.verb[1] = static_cast<char>(want.level);
    const bool ok = RQ::Ask(p, N::PropActFamily::Switch);
    if (ok) ++g_counts.asked;
    UE_LOGI("prop_act_switch: CLIENT %ls eid %u pressed %hs, level %u -- asked of the host (ok=%d)", kKinds[kind].cls, eid,
            want.on ? "on" : "off", want.level, ok ? 1 : 0);
}

// A press on a switch with no shared element id (a copy not bound to the host's prop, or a spotlight head whose tripod has none)
// has nobody to ask: it is cancelled and said once, never run on this copy alone.
sg::Verdict NobodyToAsk(int kind) {
    if (!g_noEidSaid) {
        g_noEidSaid = true;
        UE_LOGW("prop_act_switch: CLIENT a press of a %ls with no shared element id is cancelled -- the host cannot be asked (said once)",
                kKinds[kind].cls);
    }
    return sg::Verdict::Cancel;
}

// CLIENT: a press of a switched prop's own verb, cancelled here. `step` presses the hot plate's level, not its switch.
sg::Verdict Press(void* pressed, int kind, bool step) {
    void* const target = TargetOf(pressed);
    EL::ElementId eid = EL::kInvalidId;
    State cur;
    if (!ReadState(pressed, kind, cur)) return sg::Verdict::Run;
    if (!target || !PF::SharedTarget(target, EL::ElementType::Prop, eid)) return NobodyToAsk(kind);
    State want = BaseState(static_cast<uint32_t>(eid), cur);
    if (step) want.level = static_cast<uint8_t>((want.level + 1) % (kMaxLevel + 1));
    else want.on = kKinds[kind].offOnly ? false : !want.on;   // a silence press asks off, whatever the copy reads
    AskHost(target, static_cast<uint32_t>(eid), kind, want);
    return sg::Verdict::Cancel;
}

// CLIENT: the player's verb entered a watched body. The action menu's number says which press it is; the right click and the
// head's toggle are the switch itself.
sg::Verdict PrePress(const sg::Call& c) {
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Client || !c.object || c.object == g_applying) return sg::Verdict::Run;
    const int kind = KindOf(c.object);
    if (kind < 0 || kKinds[kind].gateAtSetFn) return sg::Verdict::Run;   // another class's action, or the beacon's open() below
    bool step = false;
    if (c.tag == kTagPress) {
        const int32_t off = R::FindParamOffset(c.function, L"action");
        if (off < 0) return sg::Verdict::Run;
        const uint8_t action = *reinterpret_cast<const uint8_t*>(c.locals + off);
        if (action == kKinds[kind].levelAction && action != 0) step = true;
        else if (action != kKinds[kind].switchAction) return sg::Verdict::Run;
    }
    return Press(c.object, kind, step);
}

// CLIENT: the beacon's `open(condition)`: the press asks for the state it wants. The host's own state applied here, and the
// beacon's own restating of its field at its begin and its load, carry the state it holds and run.
sg::Verdict PreBeacon(const sg::Call& c) {
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Client || !c.object || c.object == g_applying) return sg::Verdict::Run;
    const int kind = KindOf(c.object);
    const int32_t off = kind >= 0 && kKinds[kind].setParam ? R::FindParamOffset(c.function, kKinds[kind].setParam) : -1;
    State cur;
    EL::ElementId eid = EL::kInvalidId;
    if (kind < 0 || off < 0 || !ReadState(c.object, kind, cur)) return sg::Verdict::Run;
    if (*reinterpret_cast<const bool*>(c.locals + off) == cur.on) return sg::Verdict::Run;   // restating what it holds
    if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return NobodyToAsk(kind);
    State want = BaseState(static_cast<uint32_t>(eid), cur);
    want.on = !want.on;
    AskHost(c.object, static_cast<uint32_t>(eid), kind, want);
    return sg::Verdict::Cancel;
}

// CLIENT: the smoke detector's once-a-second check for fire is the host's, whose fires are the shared ones.
sg::Verdict PreSmokeCheck(const sg::Call&) {
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Client) return sg::Verdict::Run;
    ++g_counts.checkCancelled;
    if (!g_checkSaid) {
        g_checkSaid = true;
        UE_LOGI("prop_act_switch: CLIENT the smoke detector's own fire check is cancelled (the host's fires are the shared ones)");
    }
    return sg::Verdict::Cancel;
}

// CLIENT: the host's answer to an ask of ours, granted or refused (the refusal's line is prop_act's).
void OnReply(uint32_t eid, const PF::Verb&, bool) {
    ++g_counts.replies;
    g_counts.lastReplyEid = eid;
}

// ---- the host's half ----

// HOST: the watched body ended, whoever ran it (a press, the smoke detector's own check, a cord): the state is told when it moved.
void PostBody(const sg::Call& c) {
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Host || !c.object) return;
    if (void* const target = TargetOf(c.object)) coop::prop_act_state::Changed(target);
}

// The beacon's `open` ended: on the host the state is told, and on a client a state held for it that did not land is offered
// again (the beacon's one event, below the recheck).
void PostBeacon(const sg::Call& c) {
    PostBody(c);
    N::Session* const s = Linked();
    if (!s || s->role() != N::Role::Client || !c.object || c.object == g_applying) return;
    g_retrying = true;
    coop::prop_act_state::Retry(c.object);
    g_retrying = false;
}

// The held remote's record is read and sent again after its left click; the lane takes it only for this player's own hand item.
// The drill's red (a developer knob, off) sends none.
void PostRemoteLink(const sg::Call& c) {
    static const bool s_red = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_remote_resend_off);
    if (!s_red) coop::hand_record_sync::NoteHeldItemChanged(c.object);
}

// The head of a spotlight was made: on the host its state is told; on a client the state held for the tripod, which had no head to
// land on, is written now.
void PostInit(const sg::Call& c) {
    if (!c.object) return;
    PostBody(c);
    g_retrying = true;
    coop::prop_act_state::Retry(c.object);
    g_retrying = false;
}

// The verb is the wanted state: on (0 or 1), level, and nothing else.
bool VerbFits(const char (&verb)[N::kPropActVerbBytes]) {
    if (static_cast<uint8_t>(verb[0]) > 1) return false;
    for (size_t i = 2; i < sizeof(verb); ++i)
        if (verb[i] != 0) return false;
    return true;
}

// The state asked, with a level past the plate's range kept to its top, and a level on a kind that has none dropped. The drill's red
// takes the level as it came.
State WantedOf(const char (&verb)[N::kPropActVerbBytes], int kind) {
    State want;
    want.on = verb[0] != 0;
    const uint8_t level = static_cast<uint8_t>(verb[1]);
    if (LevelNoClamp()) want.level = level;
    else want.level = kKinds[kind].level ? (level < kMaxLevel ? level : static_cast<uint8_t>(kMaxLevel)) : 0;
    return want;
}

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* target) {
    if (HostRefuseOn()) return Tally::FitFamilyRule;
    if (!VerbFits(req.verb)) return Tally::FitFamilyArg;
    void* const obj = SwitchedOf(target);
    const int kind = KindOf(obj);
    State cur;
    if (!ReadState(obj, kind, cur)) return Tally::FitFamilyUnread;
    const State want = WantedOf(req.verb, kind);
    if (kKinds[kind].offOnly && want.on && !cur.on && !OffOnlyOff()) return Tally::FitFamilyRule;   // the host's fires sound it
    if (want.on && !cur.on && !Fueled(obj, kind)) return Tally::FitFamilyRule;   // the oil lamp's own action lights none dry
    return std::nullopt;
}

// The press on the host's copy, as the asker's would have run it: the prop's own body, whose end is watched (PostBody) and tells
// every peer. A press that changes nothing (the asker's copy was behind) is answered with the host's state, to the asker alone.
bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* target) {
    void* const obj = SwitchedOf(target);
    const int kind = KindOf(obj);
    State cur;
    if (!ReadState(obj, kind, cur)) return false;
    const State want = WantedOf(req.verb, kind);
    if (cur == want) {
        coop::prop_act_state::SendStateTo(slot, target);
        return true;
    }
    Apply(obj, kind, want, false);
    State after;
    if (!ReadState(obj, kind, after) || !(after == want)) {
        ++g_counts.unlanded;
        return false;
    }
    ++g_counts.ran;
    if (cur.on != want.on) ClickFor(obj, kind);   // the host's own copy is where the press happened for this machine
    coop::prop_act_state::Changed(target);
    UE_LOGI("prop_act_switch: HOST slot %u switched %ls eid %u %hs, level %u", static_cast<unsigned>(slot), kKinds[kind].cls,
            EidOf(target), want.on ? "on" : "off", want.level);
    return true;
}

// The fields the switch owns of the save record, on every peer: the bit rides these classes' records at bools[1][0] (each class's
// getData, loadData), and the state kind is its only carrier now (a record that births a copy leaves the class default). The rest
// of each record (the desk lamp's neck aim, the tripod's angle) stays the record lane's, and the hot plate's record carries no switch.
void Install() {
    using ue_wrap::save_record::RecordGroup;
    for (const wchar_t* cls : kRecordCarriers)
        coop::prop_record_claims::DeclareFieldsOwnedElsewhere(cls, {{RecordGroup::Bools, 1, 0, 1}},
                                                              coop::prop_record_claims::KeepScope::EveryPeer);
}

// The session ended: this session's counts, its once-said lines and its rechecks go.
void OnDisconnect() {
    g_counts = Counts{};
    g_checkSaid = false;
    g_noEidSaid = false;
    g_recheckFullSaid = false;
    g_rechecks.clear();
    g_retrying = false;
    g_applying = nullptr;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowDesk, kTagBase + 0, nullptr, "desk lamp", kBodyDead, &PostBody},
    {kRowFloor, kTagBase + 1, nullptr, "floor lamp", kBodyDead, &PostBody},
    {kRowWall, kTagBase + 2, nullptr, "wall light", kBodyDead, &PostBody},
    {kRowSpot, kTagBase + 3, nullptr, "spotlight head", kBodyDead, &PostBody},
    {kRowPad, kTagBase + 4, nullptr, "hot plate", kBodyDead, &PostBody},
    {kRowBeacon, kTagBase + 5, &PreBeacon, "beacon", kBeaconDead, &PostBeacon},
    {kRowSmoke, kTagBase + 6, nullptr, "smoke alarm", kBodyDead, &PostBody},
    {kRowLamp, kTagBase + 7, nullptr, "arir lamp", kBodyDead, &PostBody},
    {kRowOilLamp, kTagBase + 8, nullptr, "oil lamp", kBodyDead, &PostBody},
    {kRowSmokeCheck, kTagSmokeCheck, &PreSmokeCheck, "smoke check", kSmokeCheckDead, nullptr},
    {kRowInit, kTagInit, nullptr, "spotlight head's making", kInitDead, &PostInit},
    {kRowRemoteLink, kTagRemoteLink, nullptr, "TV remote link", kRemoteDead, &PostRemoteLink},
    {kRowAction, kTagPress, &PrePress, "action press", kPressDead, nullptr},
    {kRowDeskRmb, kTagPress + 1, &PrePress, "desk lamp right click", kPressDead, nullptr},
    {kRowFloorRmb, kTagPress + 2, &PrePress, "floor lamp right click", kPressDead, nullptr},
    {kRowToggle, kTagPress + 3, &PrePress, "spotlight head toggle", kPressDead, nullptr},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Switch),
    .name = "switch",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .serveBudget = {4.0f, 4.0f},   // a press is a click: an honest sender's rate is a few a second at the most
    .queueDepth = 8,
    .applyHostRun = &ApplyHostRun,
    .wanted = true,
    .ignoresReservation = true,   // a toggle holds nothing of the slot's and moves nothing of another's
    .ignoresHold = true,          // and does not move its prop, which the host may carry or a hook may pull
    .onReply = &OnReply,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &ReadBytes,
    .write = &WriteBytes,
    .valid = &ValidBytes,
    .install = &Install,
    .remoteReach = true,          // a TV remote's right use presses its linked light from anywhere
};
const PF::Registrar kRegister(kFamily);

}  // namespace

void Tick() {
    if (g_rechecks.empty()) return;
    const uint64_t now = N::NowMs();
    void* due[kMaxRechecks];
    size_t n = 0;
    for (size_t i = 0; i < g_rechecks.size();) {
        Recheck& r = g_rechecks[i];
        if (!r.ref.Alive()) {
            g_rechecks.erase(g_rechecks.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (now >= r.nextMs) {
            r.nextMs = now + kRecheckMs;
            if (r.left) --r.left;
            due[n++] = r.ref.Raw();
        }
        ++i;
    }
    // The write a retry makes may disarm its beacon, so each is found again after it; one with no tries left is said and let go.
    for (size_t k = 0; k < n; ++k) {
        g_retrying = true;
        coop::prop_act_state::Retry(due[k]);
        g_retrying = false;
        for (size_t i = 0; i < g_rechecks.size(); ++i)
            if (g_rechecks[i].ref.Is(due[k]) && g_rechecks[i].left == 0) {
                UE_LOGW("prop_act_switch: CLIENT beacon eid %u did not take the host's state in %u tries -- it waits for its next "
                        "open or its bind", EidOf(due[k]), static_cast<unsigned>(kRecheckTries));
                g_rechecks.erase(g_rechecks.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
    }
}

Counts Read() { return g_counts; }

}  // namespace coop::prop_act_switch
