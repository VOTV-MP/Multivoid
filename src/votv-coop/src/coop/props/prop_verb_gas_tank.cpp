// coop/props/prop_verb_gas_tank.cpp -- the prop verb lane's Firetank gas tank (prop_firetankGastank_C, and its subclasses).
//
// 0.9.0n prop_firetankGastank_C: a gas can held to it (playerUsedOn) is filled from its `fuel`. A client's fill runs on its
// own copy (the can is its hand's) and the fuel it took is asked of the host (op 33, hundredths in arg[0..1], at most
// 100), whose copy loses it; the sweep names the tank's fuel to every peer (kind 36), as an oil lamp's: its bits, and a
// coarse step of it as the change.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

// prop_firetankGastank_C: a gas can held to it is filled from its `fuel`. A client's fill runs here (the can is its hand's)
// and the fuel it took is asked of the host (op 33); the sweep names the tank's fuel.
UE_FACT_FN(kRowGastankUse, "prop_verb_sync", L"prop_firetankGastank_C", L"playerUsedOn", Declared);
constexpr int kTagGastankUse = 0x50565345;  // 'PVS'

constexpr const wchar_t* kGastank = L"prop_firetankGastank_C";
constexpr const wchar_t* kClasses[] = {kGastank, nullptr};
constexpr uint8_t kKindTankFuel = 36;
constexpr uint8_t kOpDrain = 33;
constexpr float kReachCm = 400.f;
constexpr float kMaxTake = 100.f;          // a fill takes at most this much fuel
constexpr uint32_t kMaxTakeHundredths = 10000;

bool g_installed = false;
bool g_settled = false;

// The fuel's coarse step, the change the sweep sends: 0 empty, then one per 5 fuel, 255 at 1270 and past.
uint8_t FuelStep(float v) { return static_cast<uint8_t>(v <= 0.f ? 0 : v >= 1270.f ? 255 : static_cast<int>(v / 5.f) + 1); }

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kGastank) ? kKindTankFuel : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindTankFuel; }

// A gas tank's fuel, as an oil lamp's: its bits, and a coarse step of it as the change.
bool Read(void* prop, N::PropVerbStatePayload& p) {
    const float* const f = FloatAt(prop, L"fuel");
    const float v = f ? *f : 0.f;
    std::memcpy(&p.value, &v, sizeof(v));
    p.flags = FuelStep(v);
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: the fuel is its state either way*/) {
    float v = 0.f;
    std::memcpy(&v, &p.value, sizeof(v));
    if (float* const f = FloatAt(prop, L"fuel"); f && std::isfinite(v) && v >= 0.f) *f = v;
}

bool Valid(const N::PropVerbStatePayload& p) {
    float v = 0.f;
    std::memcpy(&v, &p.value, sizeof(v));
    return p.granted == 0 && std::isfinite(v) && v >= 0.f && p.flags == FuelStep(v);
}

bool OwnsVerb(uint8_t op) { return op == kOpDrain; }
float ReachOf(uint8_t op) { return op == kOpDrain ? kReachCm : 0.f; }

// HOST: the fuel a client's can took (arg[0..1], hundredths, at most 100), its sender in reach of the tank.
bool Judge(N::Session& s, uint8_t slot, void* prop, const N::PropVerbAskPayload& p) {
    const uint32_t eid = EidOf(prop);
    const uint32_t v = static_cast<uint32_t>(p.arg[0]) | (static_cast<uint32_t>(p.arg[1]) << 8);
    float* const f = FloatAt(prop, L"fuel");
    if (p.op != kOpDrain || !IsKind(prop, kGastank) || p.arg[2] || v > kMaxTakeHundredths) {
        Refuse(s, slot, eid, Why::BadOp, prop);
        return true;
    }
    if (!f || !(*f > 0.f)) {  // no tank's fuel, or empty
        Refuse(s, slot, eid, Why::NotNow, prop);
        return true;
    }
    // The fuel the asker's can took, off the host's tank.
    const float took = static_cast<float>(v) / 100.f;
    *f = std::fmax(0.f, *f - std::fmin(took, kMaxTake));
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's fill took %.2f fuel of gas tank eid %u (%.2f left)", static_cast<unsigned>(slot), took,
            eid, *f);
    Changed(prop);
    return true;
}

// ---- the watch ----

// CLIENT: a gas tank's fill of the held can runs here; the fuel it took (hundredths, at most 100) is asked of the host.
void* g_tank = nullptr;
float g_tankBefore = 0.f;

sg::Verdict OnGastankUsePre(const sg::Call& c) {
    g_tank = nullptr;
    if (!Live() || !IsKind(c.object, kGastank)) return sg::Verdict::Run;
    const float* const f = FloatAt(c.object, L"fuel");
    g_tank = c.object;
    g_tankBefore = f ? *f : 0.f;
    return sg::Verdict::Run;
}
void OnGastankUsePost(const sg::Call& c) {
    if (!c.object || c.object != g_tank || !Live()) return;
    g_tank = nullptr;
    const float* const f = FloatAt(c.object, L"fuel");
    const float took = f ? g_tankBefore - *f : 0.f;
    if (!(took > 0.f)) return;
    const uint32_t v = static_cast<uint32_t>(std::lround(std::fmin(took, kMaxTake) * 100.f));
    if (Ask(c.object, kOpDrain, static_cast<uint8_t>(v & 0xFF), static_cast<uint8_t>((v >> 8) & 0xFF)))
        UE_LOGI("prop_verb: CLIENT a gas tank's fill (%.2f fuel) at eid %u -- told the host", took, EidOf(c.object));
}

const Watch kWatches[] = {
    {&kRowGastankUse, kTagGastankUse, &OnGastankUsePre, &OnGastankUsePost},
};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the gas tank");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the gas tank");
    return g_settled;
}

void Reset() { g_tank = nullptr; }

}  // namespace

const Family kGasTank{.name = L"the gas tank",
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
                      .reachOf = &ReachOf,
                      .install = &Install,
                      .settle = &Settle,
                      .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
