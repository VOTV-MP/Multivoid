// coop/props/prop_act_car_charger.cpp -- the car battery charger's clips (family 66 of prop_act's registry); see
// coop/props/prop_act_car_charger.h.
//
// 0.9.0n prop_carBatteryCharger_C: action 7 on a clip hangs it on the player (`isDragging`, `draggingRed` which one) and binds `used`
// to the use key, whose release over a battery's pin sets `carBatteryRed` or `carBatteryBlue` and `pluggedRedToRed` or
// `pluggedBlueToRed`; anywhere else leaves the clip off. setup docks both clips: it marks the battery's pins (`plugged_red`,
// `plugged_blue`, which keep it from being taken up) and attaches the meshes and the constraints. ReceiveTick, with the cord in and
// both clips on, adds dt / 60 to the battery's `battery`; a red clip not on red with a blue one not on blue blows up instead.

#include "coop/props/prop_act_car_charger.h"

#include "prop_act_kit.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace coop::prop_act_car_charger {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace sg = ue_wrap::script_gate;
namespace PF = coop::prop_act_families;
namespace K  = coop::prop_act_kit;
namespace CC = ue_wrap::component_calls;
using coop::prop_act_host::Tally;

UE_FACT_FN(kRowUsed, "prop_act_car_charger", L"prop_carBatteryCharger_C", L"used", Declared);
UE_FACT_FN(kRowTick, "prop_act_car_charger", L"prop_carBatteryCharger_C", L"ReceiveTick", Declared);
constexpr int kTagUsed = 0x50434301, kTagTick = 0x50434302;   // "PCC" 1..2

constexpr const wchar_t* kClasses[] = {L"prop_carBatteryCharger_C", nullptr};
constexpr const wchar_t* kBattery = L"prop_atvcarbattery_C";
constexpr uint8_t kStateKind = 66;
constexpr uint8_t kOpClip = 1;                  // verb[1] the clip (0 red, 1 blue), verb[2] on the red pin, verb[3..6] the battery's id
constexpr size_t kArgLen = 6;
constexpr uint8_t kBitDone = 4;                 // the state's flags: bits 0 and 1 a clip on a red pin, bit 2 the charge is full
constexpr uint8_t kStateLen = 1 + 2 * sizeof(uint32_t) + sizeof(float);
constexpr float kNoCharge = -1.f, kFull = 100.f;
constexpr float kCordUU = 1000.f;               // a battery further than this from the charger is not the one its clip reached
constexpr const char* kUsedDead = "a clip put on a car battery shows on the player's own copy only, and the battery charges for no one else";
constexpr const char* kTickDead = "each copy charges a car battery by itself, and the charge is told at the next clip";

R::InstanceOffset s_battery[kClips] = {R::InstanceOffset(L"carBatteryRed"), R::InstanceOffset(L"carBatteryBlue")};
constexpr const wchar_t* kToRed[kClips] = {L"pluggedRedToRed", L"pluggedBlueToRed"};
const wchar_t* PinFlag(bool red) { return red ? L"plugged_red" : L"plugged_blue"; }

struct State {
    uint32_t battery[kClips] = {};   // 0 a clip on none
    bool toRed[kClips] = {};
    bool done = false;
    float charge = kNoCharge;        // of the red clip's battery, or the blue one's
};

void** SlotOf(void* charger, int clip) {
    const int32_t off = charger ? s_battery[clip].Of(charger) : -1;
    return off >= 0 ? reinterpret_cast<void**>(static_cast<char*>(charger) + off) : nullptr;
}

void* Live(void* actor) { return actor && R::IsLive(actor) ? actor : nullptr; }

void* BatteryOf(uint32_t eid) {
    void* const a = eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr;
    return a && K::IsKind(a, kBattery) ? a : nullptr;
}

uint32_t EidOf(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    return eid == EL::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

// The clip this machine's player has in hand, -1 none: its release docks it, whatever is told meanwhile.
int Dragged(void* charger) { return !K::GetBool(charger, L"isDragging") ? -1 : K::GetBool(charger, L"draggingRed") ? 0 : 1; }

bool ReadState(void* charger, State& s) {
    s = State{};
    void* of = nullptr;
    for (int i = 0; i < kClips; ++i) {
        void** const at = SlotOf(charger, i);
        if (!at) return false;
        void* const battery = Live(*at);
        s.battery[i] = EidOf(battery);
        s.toRed[i] = s.battery[i] && K::GetBool(charger, kToRed[i]);
        if (!of && s.battery[i]) of = battery;
    }
    s.done = K::GetBool(charger, L"doneCharging");
    if (const float* const charge = of ? K::FloatAt(of, L"battery") : nullptr)
        s.charge = *charge >= 0.f ? std::fmin(*charge, kFull) : 0.f;
    return true;
}

void Spark(void* charger, bool red) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(charger), L"sparkEffect"));
    if (f.valid() && f.Set<bool>(L"red", red)) ue_wrap::Call(charger, f);
}

// CLIENT: the chargers whose held state names a battery that has no copy here yet.
std::vector<ue_wrap::CachedObjRef> g_waiting;

void NoteWaiting(void* charger, bool waits) {
    for (size_t i = g_waiting.size(); i-- > 0;)
        if (!g_waiting[i].Alive() || g_waiting[i].Is(charger)) g_waiting.erase(g_waiting.begin() + static_cast<ptrdiff_t>(i));
    if (!waits) return;
    g_waiting.emplace_back();
    g_waiting.back().Set(charger);
}

// The clips as given, docked by the game's own setup. A clip in this player's hand is left there, and one whose battery is not here
// (it is not bound yet) is left where it is and said in `missing`.
bool WriteState(void* charger, const State& s, bool sparks, bool* missing = nullptr) {
    const int dragged = Dragged(charger);
    bool move[kClips] = {};
    void* to[kClips] = {};
    void** at[kClips] = {};
    for (int i = 0; i < kClips; ++i) {
        if (!(at[i] = SlotOf(charger, i))) return false;
        to[i] = BatteryOf(s.battery[i]);
        if (i == dragged) continue;
        if (s.battery[i] && !to[i]) {
            if (missing) *missing = true;
            continue;
        }
        move[i] = Live(*at[i]) != to[i] || (to[i] && K::GetBool(charger, kToRed[i]) != s.toRed[i]);
    }
    for (int i = 0; i < kClips; ++i)   // both off first: the clips may trade pins
        if (void* const old = move[i] ? Live(*at[i]) : nullptr) K::SetBool(old, PinFlag(K::GetBool(charger, kToRed[i])), false);
    for (int i = 0; i < kClips; ++i) {
        if (!move[i]) continue;
        *at[i] = to[i];
        K::SetBool(charger, kToRed[i], s.toRed[i]);
        if (to[i]) K::SetBool(to[i], PinFlag(s.toRed[i]), true);
    }
    const bool lamp = K::GetBool(charger, L"doneCharging") != s.done;
    K::SetBool(charger, L"doneCharging", s.done);
    if (void* const battery = s.battery[0] ? to[0] : to[1])   // the charge is of the red clip's battery when it has one
        if (float* const charge = s.charge >= 0.f ? K::FloatAt(battery, L"battery") : nullptr) *charge = s.charge;
    if ((move[0] || move[1]) && dragged < 0) CC::CallParamlessNamed(charger, L"setup");   // its release runs it for a dragged one
    else if (lamp) CC::CallParamlessNamed(charger, L"setBulb");
    for (int i = 0; i < kClips; ++i)
        if (sparks && move[i] && to[i]) Spark(charger, i == 0);
    return true;
}

// ---- the state's bytes ----

bool Read(void* charger, uint8_t* buf, uint8_t& len) {
    State s;
    if (!ReadState(charger, s)) return false;
    buf[0] = static_cast<uint8_t>((s.toRed[0] ? 1 : 0) | (s.toRed[1] ? 2 : 0) | (s.done ? kBitDone : 0));
    std::memcpy(buf + 1, s.battery, sizeof(s.battery));
    std::memcpy(buf + 1 + sizeof(s.battery), &s.charge, sizeof(s.charge));
    len = kStateLen;
    return true;
}

State Unpack(const uint8_t* buf) {
    State s;
    s.toRed[0] = (buf[0] & 1) != 0;
    s.toRed[1] = (buf[0] & 2) != 0;
    s.done = (buf[0] & kBitDone) != 0;
    std::memcpy(s.battery, buf + 1, sizeof(s.battery));
    std::memcpy(&s.charge, buf + 1 + sizeof(s.battery), sizeof(s.charge));
    return s;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    if (len != kStateLen || buf[0] > 7) return false;
    const State s = Unpack(buf);
    return std::isfinite(s.charge) && (s.charge == kNoCharge || (s.charge >= 0.f && s.charge <= kFull));
}

bool Write(void* charger, const uint8_t* buf, uint8_t len, bool join) {
    bool missing = false;
    if (len != kStateLen || !WriteState(charger, Unpack(buf), !join, &missing)) return false;
    NoteWaiting(charger, missing);
    return !missing;   // held by the state engine until the battery binds (OnBound) or a newer state comes
}

// Told at each clip, at the full mark and at each whole percent of the charge between them.
uint64_t Signature(const uint8_t* buf, uint8_t) {
    const State s = Unpack(buf);
    uint64_t sig = buf[0];
    for (const uint32_t eid : s.battery) sig = sig * 0x100000001b3ull + eid;
    return sig * 0x100000001b3ull + (s.charge < 0.f ? 0u : 1u + static_cast<uint32_t>(s.charge));
}

// ---- the watches ----

bool Pressed(const sg::Call& c) {
    static R::ParamOffset s_pressed(L"pressed");
    const int32_t off = c.function && c.locals ? s_pressed.Of(c.function) : -1;
    return off < 0 || c.locals[off] != 0;
}

// The clip was let go: the game's body has docked it on this copy. The host tells it; a client asks for it, and a refusal is
// answered with the host's own clips.
void PostUsed(const sg::Call& c) {
    if (!c.object || Pressed(c)) return;
    if (K::IsHost()) {
        coop::prop_act_state::Changed(c.object);
        return;
    }
    if (!K::IsClient() || GateOff()) return;
    const int clip = K::GetBool(c.object, L"draggingRed") ? 0 : 1;
    void** const at = SlotOf(c.object, clip);
    if (!at) return;
    const uint32_t eid = EidOf(Live(*at));
    uint8_t arg[kArgLen] = {static_cast<uint8_t>(clip), static_cast<uint8_t>(eid && K::GetBool(c.object, kToRed[clip]) ? 1 : 0)};
    std::memcpy(arg + 2, &eid, sizeof(eid));
    const bool ok = K::Ask(c.object, EL::ElementType::Prop, N::PropActFamily::CarCharger, kOpClip, arg, sizeof(arg));
    UE_LOGI("prop_act_car_charger: CLIENT the %s clip on battery eid %u asked of the host (ok=%d)", clip == 0 ? "red" : "blue", eid,
            ok ? 1 : 0);
}

// CLIENT: the charge, the full mark and the blast of clips put on wrong are the host's.
sg::Verdict PreTick(const sg::Call& c) {
    EL::ElementId eid = EL::kInvalidId;
    return K::IsClient() && c.object && !GateOff() && PF::SharedTarget(c.object, EL::ElementType::Prop, eid) ? sg::Verdict::Cancel
                                                                                                           : sg::Verdict::Run;
}

void PostTick(const sg::Call& c) {
    if (K::IsHost() && c.object) coop::prop_act_state::Changed(c.object);
}

// ---- the host's half ----

struct Ask {
    int clip = 0;
    bool toRed = false;
    uint32_t battery = 0;
};

bool Decode(const PF::Verb& verb, Ask& a) {
    if (static_cast<uint8_t>(verb[0]) != kOpClip || !K::ZeroFrom(verb, 1 + kArgLen)) return false;
    const uint8_t clip = static_cast<uint8_t>(verb[1]), red = static_cast<uint8_t>(verb[2]);
    std::memcpy(&a.battery, verb + 3, sizeof(a.battery));
    a.clip = clip;
    a.toRed = red != 0;
    return clip < kClips && red <= 1 && (a.battery || !red);
}

std::optional<Tally> Judge(N::Session&, uint8_t, const N::PropActRequestPayload& req, void* charger) {
    Ask a;
    State now;
    if (!Decode(req.verb, a)) return Tally::FitFamilyArg;
    if (!ReadState(charger, now)) return Tally::FitFamilyUnread;
    if (Dragged(charger) == a.clip) return Tally::FitFamilyRule;   // the host's player has that clip in hand
    if (!a.battery) return std::nullopt;
    void* const battery = BatteryOf(a.battery);
    if (!battery) return Tally::FitFamilyArg;
    ue_wrap::FVector from{}, to{};
    if (!ue_wrap::engine::TryGetActorLocation(charger, from) || !ue_wrap::engine::TryGetActorLocation(battery, to)) return Tally::FitFamilyUnread;
    const float x = to.X - from.X, y = to.Y - from.Y, z = to.Z - from.Z;
    if (x * x + y * y + z * z > kCordUU * kCordUU) return Tally::FitFamilyRule;
    // One clip to a pin, the game's own rule; the clip's own pin is free to it.
    const bool own = now.battery[a.clip] == a.battery && now.toRed[a.clip] == a.toRed;
    if (!own && K::GetBool(battery, PinFlag(a.toRed))) return Tally::FitFamilyRule;
    return std::nullopt;
}

bool ApplyHostRun(N::Session&, uint8_t slot, const N::PropActRequestPayload& req, void* charger) {
    const K::HostRunScope running;
    Ask a;
    State s;
    if (!Decode(req.verb, a) || !ReadState(charger, s)) return false;
    s.battery[a.clip] = a.battery;
    s.toRed[a.clip] = a.toRed;
    s.charge = kNoCharge;   // the battery keeps its own
    if (!WriteState(charger, s, true)) return false;
    UE_LOGI("prop_act_car_charger: HOST slot %u put the %s clip on battery eid %u, the %s pin", static_cast<unsigned>(slot),
            a.clip == 0 ? "red" : "blue", a.battery, a.toRed ? "red" : "blue");
    coop::prop_act_state::Changed(charger);
    return true;
}

// ---- the registry's entry ----

const PF::WatchDef kWatches[] = {
    {kRowUsed, kTagUsed, nullptr, "clip let go", kUsedDead, &PostUsed},
    {kRowTick, kTagTick, &PreTick, "tick", kTickDead, &PostTick},
};

const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::CarCharger),
    .name = "car battery charger",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::HostRun,
    .watches = kWatches,
    .watchCount = sizeof(kWatches) / sizeof(kWatches[0]),
    .judge = &Judge,
    .queueDepth = 4,              // both clips, off and on again
    .applyHostRun = &ApplyHostRun,
    .reachUU = 600.0f,            // the player lets go at the battery, a clip's cord away
    .ignoresReservation = true,   // a clip takes nothing and moves neither prop
    .ignoresHold = true,
    .onReply = &K::OnReply,
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
    .signature = &Signature,
    .onWorldReady = [] { g_waiting.clear(); },
};
const PF::Registrar kRegister(kFamily);

}  // namespace

void* ClipBattery(void* charger, int clip, bool& toRed) {
    void** const at = SlotOf(charger, clip);
    toRed = at && K::GetBool(charger, kToRed[clip]);
    return at ? Live(*at) : nullptr;
}

void OnBound(void* actor) {
    if (g_waiting.empty() || !K::IsKind(actor, kBattery)) return;
    const std::vector<ue_wrap::CachedObjRef> waiting = g_waiting;   // a retry writes, and a write changes the list
    for (const ue_wrap::CachedObjRef& ref : waiting) {
        void* const charger = ref.Get();
        // As at the charger's own bind: the clip went on before this copy of the battery was made, so no spark plays.
        if (const uint32_t eid = EidOf(charger)) coop::prop_act_state::Retry(charger, eid);
    }
}

bool GateOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::car_charger_gate_off);
    return off;
}

}  // namespace coop::prop_act_car_charger
