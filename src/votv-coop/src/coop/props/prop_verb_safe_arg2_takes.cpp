// coop/props/prop_verb_safe_arg2_takes.cpp -- the prop verb lane's safe (prop_safe_C), Arg2 (prop_arg2_C), wire switch
// (prop_wireComponent_switch_C), oil lamp's fuel (prop_lamp_C), counted takes (prop_pumpkinpie_C, prop_food_shrimp_C),
// popcorn bag (prop_popcorn_C) and time clock (prop_timeclock_C), and their subclasses.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <unordered_set>

// 0.9.0n prop_safe_C: cracked (its door's checkPass) or hacked, it unlocks and `opened` spawns its `objects` where it
// stands. A client's is asked of the host, whose copy unlocks and opens once; the loot is the host's births. The safe has
// no state of the lane's: its opening is an op on a prop of no kind (`targets`).
// prop_arg2_C: a shrimp's hit feeds it (a `shrimp_e`, its `size` up, at past 25 an egg). Whichever copy the shrimp struck
// ran it, so a client's copy fed alone; a client refuses the hit and the sweep names `size` (its own `upd`).
// prop_wireComponent_switch_C: the sweep names its state (`active`), the host's circuit's; a client's copy flips by its own
// action 5 with no player (wire_sync sends a flip only for this machine's own player), its sprite with it.
// prop_lamp_C (the oil lamp): its switch is prop_switch_sync's; a copy with no fuel would refuse its user's light, so the
// sweep names its fuel: its bits as the value, and a coarse step of it as the change (its burn would make every frame one).
// prop_pumpkinpie_C and prop_food_shrimp_C: a take hands a slice or drops a shrimp and counts one off (`piecesLeft`,
// `shrimps`). A client's take runs here and its count's fall is asked of the host; the sweep names the count.
// prop_popcorn_C: a running microwave's wave pops it on every copy, a roll each. A client refuses it: the host's pops.
// prop_timeclock_C: its right use slows or speeds the whole world (setGlobalTimeDilation) on the user's machine alone. A
// client refuses it.

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowSafeOpened, "prop_verb_sync", L"prop_safe_C", L"opened", Declared);
UE_FACT_FN(kRowPopcorn, "prop_verb_sync", L"prop_popcorn_C", L"microwave", Declared);
UE_FACT_FN(kRowTimeclock, "prop_verb_sync", L"prop_timeclock_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowPieTake, "prop_verb_sync", L"prop_pumpkinpie_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowShrimpTake, "prop_verb_sync", L"prop_food_shrimp_C", L"actionOptionIndex", Declared);
UE_FACT_FN(kRowArg2Hit, "prop_verb_sync", L"prop_arg2_C",
           L"BndEvt__StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature", Declared);
constexpr int kTagArg2Hit = 0x50565337, kTagSafeOpened = 0x50565338, kTagPopcorn = 0x50565339, kTagTimeclock = 0x5056533A,
              kTagPieTake = 0x5056533B, kTagShrimpTake = 0x5056533C;  // 'PVS'

constexpr const wchar_t* kSafe = L"prop_safe_C";
constexpr const wchar_t* kArg2 = L"prop_arg2_C";
constexpr const wchar_t* kSwitch = L"prop_wireComponent_switch_C";
constexpr const wchar_t* kOilLamp = L"prop_lamp_C";
constexpr const wchar_t* kPie = L"prop_pumpkinpie_C";
constexpr const wchar_t* kShrimp = L"prop_food_shrimp_C";
constexpr const wchar_t* kClasses[] = {kArg2, kSwitch, kPie, kShrimp, kOilLamp, nullptr};  // the safe keeps no state
constexpr uint8_t kKindArg2 = 31, kKindSwitch = 32, kKindCount = 33, kKindLampFuel = 34;
constexpr uint8_t kOpSafeOpen = 29, kOpCountDown = 30;
constexpr uint8_t kActFlip = 5;  // a wire switch's flip
constexpr uint8_t kOn = 1;       // a wire switch's `active`
constexpr int32_t kMaxCount = 0xFFFF;
constexpr float kReachCm = 400.f;

bool g_installed = false;
bool g_settled = false;
// HOST: the safes whose opening a client asked, so a second ask makes nothing twice.
std::unordered_set<uint32_t> g_opened;
// CLIENT: the counted prop whose take runs now, and its count before it.
void* g_counted = nullptr;
int32_t g_countBefore = 0;

// The count a counted prop keeps.
const wchar_t* CountField(void* o) { return IsKind(o, kPie) ? L"piecesLeft" : IsKind(o, kShrimp) ? L"shrimps" : nullptr; }

// An oil lamp's fuel as its change: none 0, then one step for each 5, 255 from 254 up.
uint8_t FuelStep(float v) { return static_cast<uint8_t>(v <= 0.f ? 0 : v >= 254.f ? 255 : static_cast<int>(v / 5.f) + 1); }

uint8_t KindOf(void* prop) {
    return IsKind(prop, kOilLamp)  ? kKindLampFuel
           : IsKind(prop, kSwitch) ? kKindSwitch
           : CountField(prop)      ? kKindCount
           : IsKind(prop, kArg2)   ? kKindArg2
                                   : 0;
}
bool OwnsKind(uint8_t kind) { return kind >= kKindArg2 && kind <= kKindLampFuel; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    switch (KindOf(prop)) {
    case kKindLampFuel: {
        const float* const f = FloatAt(prop, L"fuel");
        const float v = f ? *f : 0.f;
        std::memcpy(&p.value, &v, sizeof(v));
        p.flags = FuelStep(v);
        return true;
    }
    case kKindSwitch:
        p.flags = GetBool(prop, L"active") ? kOn : 0;
        p.value = 0;
        return true;
    case kKindCount:
    case kKindArg2: {
        // Its count (a take's, or the size its shrimps grow and its look shows), the low byte its state.
        const int32_t* const n = IntAt(prop, KindOf(prop) == kKindCount ? CountField(prop) : L"size");
        p.value = n ? *n : 0;
        p.flags = static_cast<uint8_t>(p.value & 0xFF);
        return true;
    }
    default:
        return false;
    }
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: each is its look either way*/) {
    if (p.kind == kKindLampFuel) {
        float v = 0.f;
        std::memcpy(&v, &p.value, sizeof(v));
        if (float* const f = FloatAt(prop, L"fuel"); f && std::isfinite(v) && v >= 0.f) *f = v;
    } else if (p.kind == kKindSwitch) {
        // Its own flip, with no player: its sprite with it.
        if (GetBool(prop, L"active") != ((p.flags & kOn) != 0))
            ue_wrap::prop_use::CallActionOptionIndex(prop, nullptr, nullptr, {}, kActFlip, nullptr);
    } else if (p.kind == kKindCount || p.kind == kKindArg2) {
        if (int32_t* const n = IntAt(prop, p.kind == kKindCount ? CountField(prop) : L"size"); n && *n != p.value) {
            *n = p.value;
            Run0(prop, L"upd");
        }
    }
}

// A lamp's fuel, finite and not below none, its step its flags; a switch's one flag; a count's or a size's low byte.
bool Valid(const N::PropVerbStatePayload& p) {
    if (p.granted != 0) return false;
    switch (p.kind) {
    case kKindLampFuel: {
        float v = 0.f;
        std::memcpy(&v, &p.value, sizeof(v));
        return std::isfinite(v) && v >= 0.f && p.flags == FuelStep(v);
    }
    case kKindSwitch: return p.flags <= kOn && p.value == 0;
    case kKindCount:
    case kKindArg2:   return p.value >= 0 && p.value <= kMaxCount && p.flags == static_cast<uint8_t>(p.value & 0xFF);
    default:          return false;
    }
}

bool OwnsVerb(uint8_t op) { return op == kOpSafeOpen || op == kOpCountDown; }
bool Targets(void* prop, uint8_t op) { return op == kOpSafeOpen && IsKind(prop, kSafe); }
float ReachOf(uint8_t op) { return OwnsVerb(op) ? kReachCm : 0.f; }

// HOST: a client's safe opening or a take's count, its sender in reach of the prop. Neither takes an argument.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const bool safe = IsKind(prop, kSafe);
    const bool counted = KindOf(prop) == kKindCount;
    if (p.arg[0] || p.arg[1] || p.arg[2] || (p.op == kOpSafeOpen && !safe) || (p.op == kOpCountDown && !counted)) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (p.op == kOpSafeOpen) {
        if (!g_opened.insert(eid).second) {
            Refuse(s, slot, eid, Why::NotNow, prop);
            return true;
        }
        // Unlocked and opened once: the loot is the host's births.
        if (bool* const locked = BoolAt(prop, L"locked")) *locked = false;
        Run0(prop, L"opened");
        Run0(prop, L"updLock");
        ++CountsRef().ran;
        UE_LOGI("prop_verb: HOST slot %u's opening of safe eid %u ran", static_cast<unsigned>(slot), eid);
        return true;
    }
    int32_t* const n = IntAt(prop, CountField(prop));
    if (!n || *n <= 0) {
        Refuse(s, slot, eid, Why::NotNow, prop);
        return true;
    }
    // One off the host's count: the slice or shrimp itself was the taker's (a hand's, or a birth the host made).
    --*n;
    Run0(prop, L"upd");
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's take of eid %u counted (%d left)", static_cast<unsigned>(slot), eid, *n);
    Changed(prop);
    return true;
}

// CLIENT: an Arg2's shrimp hit, a popcorn bag's pops and the time clock's slow or fast world are the host's.
sg::Verdict OnRefusePre(const sg::Call&) { return Live() ? sg::Verdict::Cancel : sg::Verdict::Run; }

// CLIENT: a safe's opening is the host's: its copy unlocks and spawns the loot once.
sg::Verdict OnSafeOpenedPre(const sg::Call& c) {
    if (!Live() || !IsKind(c.object, kSafe)) return sg::Verdict::Run;
    return AskOrRun(c.object, kOpSafeOpen) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

// CLIENT: a counted take (a pie's slice, a shrimp) runs here; a fall of its count is asked of the host.
sg::Verdict OnCountTakePre(const sg::Call& c) {
    g_counted = nullptr;
    if (!Live() || !CountField(c.object)) return sg::Verdict::Run;
    const int32_t* const n = IntAt(c.object, CountField(c.object));
    g_counted = c.object;
    g_countBefore = n ? *n : 0;
    return sg::Verdict::Run;
}
void OnCountTakePost(const sg::Call& c) {
    if (!c.object || c.object != g_counted || !Live()) return;
    g_counted = nullptr;
    if (!R::IsLive(c.object)) return;  // its last: the end crosses as the prop's destroy
    const int32_t* const n = IntAt(c.object, CountField(c.object));
    if (n && *n < g_countBefore) Ask(c.object, kOpCountDown);
}

const Watch kWatches[] = {{&kRowArg2Hit, kTagArg2Hit, &OnRefusePre, nullptr},
                          {&kRowSafeOpened, kTagSafeOpened, &OnSafeOpenedPre, nullptr},
                          {&kRowPopcorn, kTagPopcorn, &OnRefusePre, nullptr},
                          {&kRowTimeclock, kTagTimeclock, &OnRefusePre, nullptr},
                          {&kRowPieTake, kTagPieTake, &OnCountTakePre, &OnCountTakePost},
                          {&kRowShrimpTake, kTagShrimpTake, &OnCountTakePre, &OnCountTakePost}};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the safe, the Arg2 and the counted takes");
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), L"the safe, the Arg2 and the counted takes");
    return g_settled;
}

void Reset() {
    g_opened.clear();
    g_counted = nullptr;
    g_countBefore = 0;
}

}  // namespace

const Family kSafeArg2Takes{.name = L"the safe, the Arg2, the wire switch, the oil lamp and the counted takes",
                            .classes = kClasses,
                            .kindOf = &KindOf,
                            .ownsKind = &OwnsKind,
                            .read = &Read,
                            .write = &Write,
                            .valid = &Valid,
                            .swept = true,
                            .flagsOnly = true,
                            .judge = &Judge,
                            .ownsVerb = &OwnsVerb,
                            .targets = &Targets,
                            .reachOf = &ReachOf,
                            .install = &Install,
                            .settle = &Settle,
                            .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
