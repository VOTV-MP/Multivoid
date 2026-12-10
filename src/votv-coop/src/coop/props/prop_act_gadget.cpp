// coop/props/prop_act_gadget.cpp -- the gadgets (family 29 of prop_act's registry, state kind 14): a camcorder tripod's angles and
// a table clock's alarm, a client's turn or setting asked as the state it wants and set by the host; and a Lambert's heal, kept to
// each machine's own player.
//
// 0.9.0n. A tripod's turns (rotX+/-, rotY+/-, rotZ+/- and the wheel while used) step `angle_x`, `angle_y` and `angle_z` and run
// setAngle, which clamps them (x to 45, y to 90, z round 360) and turns its `axis`, its camcorder with it. A table clock's action 4
// opens its menu, whose setting writes `alarmHour` and `alarmMin` and runs setAlarmed; its action 5 stops its ringing, else flips
// `alarm`; its tick starts the ringing at the alarm's time on every copy alike. A client's turn or setting is cancelled at setAngle,
// setAlarmed or action 5 and asked as the WANTED state (Family::wanted: a second press before the answer asks past the first): the
// host sets its copy and tells every peer (coop/props/prop_act_state); a joiner takes it in the snapshot. A Lambert's `healing`
// heals this machine's own player whenever any pawn stands within 250 cm, a puppet too: every peer runs it only while its own
// player stands there. Ported from Ghezra/Multivoid's prop verb lane, whose half-second client poll of the clocks these replace.

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <unordered_map>

namespace coop::prop_act_gadget {
namespace {

namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace RQ = coop::prop_act_request;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowTripodAngle, "prop_act_gadget", L"prop_vidcamTripod_C", L"setAngle", Declared);
UE_FACT_FN(kRowClockUse, "prop_act_gadget", L"prop_tableclock_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowClockSet, "prop_act_gadget", L"prop_tableclock_C", L"setAlarmed", Declared);
UE_FACT_FN(kRowLambertHeal, "prop_act_gadget", L"prop_lambert_C", L"healing", Declared);
constexpr int kTagTripod = 0x504D4701, kTagClockUse = 0x504D4702, kTagClockSet = 0x504D4703, kTagLambert = 0x504D4704;   // "PMG" 1..4

enum Kind : uint8_t { kTripod, kClock, kKinds };
constexpr const wchar_t* kClasses[] = {L"prop_vidcamTripod_C", L"prop_tableclock_C", nullptr};
// The ops (verb[0]): a tripod's wanted angles (bytes 1..3, 24 bits: x + 45 in 7, y + 90 in 8, z in 9); a clock's wanted alarm
// (bytes 1..2, 13 bits: the hour in 5, the minute in 6, the alarm set in 1, its ringing in 1).
enum Op : uint8_t { kOpTurn = 1, kOpAlarm, kOpEnd };
constexpr const char* kOpName[] = {"", "tripod turn", "clock alarm"};
constexpr uint8_t kActSwitch = 5;
constexpr uint32_t kRinging = 1u << 12, kAlarmSet = 1u << 11;
constexpr uint32_t kClockBits = 0x1FFFu;
constexpr int32_t kMaxHour = 23, kMaxMinute = 59;
constexpr float kHealSphereCm = 250.f;   // the radius of the Lambert's own SphereOverlapActors (prop_lambert's healing)
constexpr const char* kDead = "a client's turn of a tripod or setting of a clock runs on its own copy alone, unasked";
constexpr const char* kHealDead = "a Lambert heals this machine's player whenever any other player stands at it";

bool AskOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_ask_off);
    return s;
}
bool TellOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::prop_act_port_tell_off);
    return s;
}

int KindOf(void* o) { return K::KindIndex(o, kClasses); }
void* g_applying = nullptr;   // the copy a state is being set on (the host's run, a client's write): its own body runs
// CLIENT: each copy's angles or alarm as the host last told it: a turn or a setting that leaves it so asks nothing.
std::unordered_map<uint32_t, uint32_t> g_known;
uint32_t EidOf(void* prop) {
    const EL::ElementId eid = EL::Registry::Get().EidForActor(prop);
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
bool Known(void* prop, uint32_t now) {
    const auto it = g_known.find(EidOf(prop));
    return it != g_known.end() && it->second == now;
}
// Whether a call came from the copy's own loadData, which restates the alarm its record holds (the game's own setAlarmed
// call there is no player's setting).
bool FromLoad(const sg::Call& c) {
    return c.callerFunction && ue_wrap::reflection::NameEquals(ue_wrap::reflection::NameOf(c.callerFunction), L"loadData");
}

// ---- a tripod's angles ----

bool PackAngles(void* tripod, uint32_t& out) {
    const int32_t* const x = K::IntAt(tripod, L"angle_x");
    const int32_t* const y = K::IntAt(tripod, L"angle_y");
    const int32_t* const z = K::IntAt(tripod, L"angle_z");
    if (!x || !y || !z || *x < -45 || *x > 45 || *y < -90 || *y > 90 || *z < 0 || *z >= 360) return false;
    out = static_cast<uint32_t>(*x + 45) | (static_cast<uint32_t>(*y + 90) << 7) | (static_cast<uint32_t>(*z) << 15);
    return true;
}
// The angles the tripod's own setAngle leaves from what an input step wrote, which it has not run on yet: x clamped to 45, y to 90,
// z wrapped into 0..359. A step past an edge (z from 355 to 360, x from 45 to 50) is still a state to ask.
bool WantedAngles(void* tripod, uint32_t& out) {
    const int32_t* const x = K::IntAt(tripod, L"angle_x");
    const int32_t* const y = K::IntAt(tripod, L"angle_y");
    const int32_t* const z = K::IntAt(tripod, L"angle_z");
    if (!x || !y || !z) return false;
    const int32_t cx = *x < -45 ? -45 : (*x > 45 ? 45 : *x);
    const int32_t cy = *y < -90 ? -90 : (*y > 90 ? 90 : *y);
    const int32_t cz = ((*z % 360) + 360) % 360;
    out = static_cast<uint32_t>(cx + 45) | (static_cast<uint32_t>(cy + 90) << 7) | (static_cast<uint32_t>(cz) << 15);
    return true;
}
bool UnpackAngles(uint32_t v, int32_t& x, int32_t& y, int32_t& z) {
    x = static_cast<int32_t>(v & 0x7F) - 45;
    y = static_cast<int32_t>((v >> 7) & 0xFF) - 90;
    z = static_cast<int32_t>((v >> 15) & 0x1FF);
    return v < (1u << 24) && x <= 45 && y <= 90 && z < 360;
}
// The angles written and the game's own setAngle run, which turns the tripod and its camcorder.
void TurnTo(void* tripod, uint32_t v) {
    int32_t x = 0, y = 0, z = 0;
    int32_t* const ax = K::IntAt(tripod, L"angle_x");
    int32_t* const ay = K::IntAt(tripod, L"angle_y");
    int32_t* const az = K::IntAt(tripod, L"angle_z");
    if (!ax || !ay || !az || !UnpackAngles(v, x, y, z)) return;
    *ax = x;
    *ay = y;
    *az = z;
    g_applying = tripod;
    CC::CallParamlessNamed(tripod, L"setAngle");
    g_applying = nullptr;
}

// ---- a clock's alarm ----

uint32_t PackClock(void* o) {
    const int32_t* const h = K::IntAt(o, L"alarmHour");
    const int32_t* const m = K::IntAt(o, L"alarmMin");
    return static_cast<uint32_t>((h ? *h : 0) & 31) | (static_cast<uint32_t>((m ? *m : 0) & 63) << 5) |
           (K::GetBool(o, L"alarm") ? kAlarmSet : 0u) | (K::GetBool(o, L"ringing") ? kRinging : 0u);
}
// A wanted alarm the clock's own menu can leave: its dial makes the hour 0..23 and the minute 0..59 (the five and six bits carry
// more).
bool ClockAlarmInRange(uint32_t v) {
    return v <= kClockBits && static_cast<int32_t>(v & 31) <= kMaxHour && static_cast<int32_t>((v >> 5) & 63) <= kMaxMinute;
}
// The alarm written and the clock's own setAlarmed and upd run (its alarmed flag and its look).
void WriteClock(void* o, uint32_t v) {
    if (int32_t* const h = K::IntAt(o, L"alarmHour")) *h = static_cast<int32_t>(v & 31);
    if (int32_t* const m = K::IntAt(o, L"alarmMin")) *m = static_cast<int32_t>((v >> 5) & 63);
    K::SetBool(o, L"alarm", (v & kAlarmSet) != 0);
    K::SetBool(o, L"ringing", (v & kRinging) != 0);
    g_applying = o;
    CC::CallParamlessNamed(o, L"setAlarmed");
    CC::CallParamlessNamed(o, L"upd");
    g_applying = nullptr;
}

// ---- the state ----

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    const int kind = KindOf(prop);
    if (kind < 0) return false;
    K::Kv kv{static_cast<uint8_t>(kind), 0, 0};
    if (kind == kTripod) {
        uint32_t packed = 0;
        kv.value = PackAngles(prop, packed) ? static_cast<int32_t>(packed) : -1;
    } else {
        kv.value = static_cast<int32_t>(PackClock(prop));
    }
    K::Pack(kv, buf, len);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    K::Kv kv;
    int32_t x = 0, y = 0, z = 0;
    if (!K::Unpack(buf, len, kv) || kv.kind >= kKinds || kv.flags != 0) return false;
    if (kv.kind == kTripod) return kv.value == -1 || (kv.value >= 0 && UnpackAngles(static_cast<uint32_t>(kv.value), x, y, z));
    return kv.value >= 0 && kv.value <= static_cast<int32_t>(kClockBits);
}

bool Write(void* prop, const uint8_t* buf, uint8_t len, bool /*join: an angle or an alarm is its look either way*/) {
    K::Kv kv;
    if (!K::Unpack(buf, len, kv) || static_cast<int>(kv.kind) != KindOf(prop)) return false;
    // Run whatever the copy's fields hold: the asker's own hold the wanted state while its mesh never turned (its setAngle or
    // setAlarmed was cancelled), and both bodies are idempotent.
    if (kv.kind == kTripod) {
        if (kv.value >= 0) TurnTo(prop, static_cast<uint32_t>(kv.value));
    } else {
        WriteClock(prop, static_cast<uint32_t>(kv.value));
    }
    if (kv.value >= 0) g_known[EidOf(prop)] = static_cast<uint32_t>(kv.value);
    return true;
}

// ---- the client's half ----

// CLIENT: the state this copy's own body would leave, asked as a wanted state and cancelled here.
sg::Verdict AskWanted(void* prop, uint8_t op, uint32_t want, size_t bytes) {
    EL::ElementId eid = EL::kInvalidId;
    if (AskOff() || !PF::SharedTarget(prop, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
    uint8_t arg[3] = {static_cast<uint8_t>(want & 0xFF), static_cast<uint8_t>((want >> 8) & 0xFF), static_cast<uint8_t>((want >> 16) & 0xFF)};
    const bool ok = K::Ask(prop, EL::ElementType::Prop, N::PropActFamily::Gadget, op, arg, bytes);
    UE_LOGI("prop_act_gadget: CLIENT %s of eid %u to 0x%x asked of the host (ok=%d)", kOpName[op], static_cast<unsigned>(eid), want,
            ok ? 1 : 0);
    return sg::Verdict::Cancel;
}

// A turn's input stepped the angles and runs setAngle: the angles it leaves are the state wanted. A copy that shows the state the
// host told already runs its own, which only clamps what the step wrote to it.
sg::Verdict PreTripod(const sg::Call& c) {
    uint32_t packed = 0;
    if (!K::IsClient() || !c.object || c.object == g_applying || !WantedAngles(c.object, packed)) return sg::Verdict::Run;
    return Known(c.object, packed) ? sg::Verdict::Run : AskWanted(c.object, kOpTurn, packed, 3);
}

// The base of a clock's press: the newest alarm asked and not answered yet, else the copy's own.
uint32_t ClockBase(void* clock) {
    EL::ElementId eid = EL::kInvalidId;
    PF::SharedTarget(clock, EL::ElementType::Prop, eid);
    const RQ::Pending* const p = RQ::NewestWanted(static_cast<uint8_t>(N::PropActFamily::Gadget), static_cast<uint32_t>(eid));
    if (!p) return PackClock(clock);
    return static_cast<uint32_t>(static_cast<uint8_t>(p->verb[1])) | (static_cast<uint32_t>(static_cast<uint8_t>(p->verb[2])) << 8);
}

// Action 5 stops the ringing, else flips the alarm.
sg::Verdict PreClockUse(const sg::Call& c) {
    if (!K::IsClient() || !c.object || c.object == g_applying || K::ActionOf(c) != kActSwitch) return sg::Verdict::Run;
    uint32_t want = ClockBase(c.object);
    want = (want & kRinging) ? (want & ~kRinging) : (want ^ kAlarmSet);
    return AskWanted(c.object, kOpAlarm, want, 2);
}

// The menu wrote the hour and the minute and runs setAlarmed: the alarm it left is the state wanted.
sg::Verdict PreClockSet(const sg::Call& c) {
    if (!K::IsClient() || !c.object || c.object == g_applying) return sg::Verdict::Run;
    const uint32_t now = PackClock(c.object);
    return FromLoad(c) || Known(c.object, now) ? sg::Verdict::Run : AskWanted(c.object, kOpAlarm, now, 2);
}

// The Lambert's beam hidden as its own body hides it when no one stands in range (`beam->SetVisibility(overlap, false)`): the
// cancelled body would leave it lit and aimed from anywhere.
void HideBeam(void* lambert) {
    void* const beam = K::Comp(lambert, L"beam");
    ue_wrap::ParamFrame f(beam ? R::FindDispatchFunctionCached(R::ClassOf(beam), L"SetVisibility") : nullptr);
    if (f.valid() && f.Set<bool>(L"bNewVisibility", false) && f.Set<bool>(L"bPropagateToChildren", false)) ue_wrap::Call(beam, f);
}

// EVERY PEER: a Lambert heals this machine's own player only while that player's capsule is in the Lambert's sphere, the test
// the game's own body makes of every player it finds.
sg::Verdict PreLambert(const sg::Call& c) {
    if (!K::Linked() || !c.object) return sg::Verdict::Run;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (me && E::TryGetActorLocation(c.object, at) && K::CapsuleNear(me, at, kHealSphereCm)) return sg::Verdict::Run;
    HideBeam(c.object);
    return sg::Verdict::Cancel;
}

// ---- the host's half ----

// HOST: its own turn or setting (its player's press, its menu) ended: the state is told when it moved.
void PostTell(const sg::Call& c) {
    if (K::IsHost() && c.object && !TellOff()) coop::prop_act_state::Changed(c.object);
}

uint32_t WantOf(const N::PropActRequestPayload& req, size_t bytes) {
    uint32_t v = 0;
    for (size_t i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(static_cast<uint8_t>(req.verb[1 + i])) << (8 * i);
    return v;
}

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* prop) {
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    if (op == 0 || op >= kOpEnd || !K::ZeroFrom(req.verb, op == kOpTurn ? 4 : 3)) return Tally::FitFamilyArg;
    if (KindOf(prop) != (op == kOpTurn ? kTripod : kClock)) return Tally::FitFamilyArg;
    int32_t x = 0, y = 0, z = 0;
    if (op == kOpTurn ? !UnpackAngles(WantOf(req, 3), x, y, z) : !ClockAlarmInRange(WantOf(req, 2))) return Tally::FitFamilyArg;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* prop) {
    const K::HostRunScope running;
    const uint8_t op = static_cast<uint8_t>(req.verb[0]);
    uint32_t want = op == kOpTurn ? WantOf(req, 3) : WantOf(req, 2);
    // The game's press stops a clock's ringing and never starts it (its tick does): a want that rings a clock that does not is
    // dropped of that bit, the rest of it stands.
    if (op == kOpAlarm && (want & kRinging) && !K::GetBool(prop, L"ringing")) want &= ~kRinging;
    if (op == kOpTurn) TurnTo(prop, want);
    else WriteClock(prop, want);
    UE_LOGI("prop_act_gadget: HOST slot %u's %s of eid %u to 0x%x ran", static_cast<unsigned>(slot), kOpName[op],
            static_cast<unsigned>(EL::Registry::Get().EidForActor(prop)), want);
    coop::prop_act_state::Changed(prop);
    return true;
}

void OnDisconnect() {
    g_applying = nullptr;
    g_known.clear();
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowTripodAngle, kTagTripod, &PreTripod, "tripod turn", kDead, &PostTell},
    {kRowClockUse, kTagClockUse, &PreClockUse, "clock alarm switch", kDead, &PostTell},
    {kRowClockSet, kTagClockSet, &PreClockSet, "clock alarm setting", kDead, &PostTell},
    {kRowLambertHeal, kTagLambert, &PreLambert, "Lambert heal", kHealDead},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Gadget),
    .name = "gadget",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .onDisconnect = &OnDisconnect,
    .serveBudget = {8.0f, 8.0f},   // a tripod's wheel steps several a second; each newer press supersedes the one pending
    .queueDepth = 8,
    .applyHostRun = &ApplyHostRun,
    .reachUU = 400.0f,
    .wanted = true,
    .ignoresReservation = true,   // a turn or a setting holds nothing and moves nothing of another's
    .ignoresHold = true,
    .onReply = &K::OnReply,
    .stateKind = 14,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_gadget
