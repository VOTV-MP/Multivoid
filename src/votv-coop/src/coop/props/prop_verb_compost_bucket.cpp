// coop/props/prop_verb_compost_bucket.cpp -- the prop verb lane's compost bucket (prop_compostBucket_C, and its subclasses).
//
// 0.9.0n prop_compostBucket_C: its freezed (each tick of the open container it is) eats the food inside by volume and builds
// `level` 0..5, `accumulate` gathering toward the next; scrap paper used on it at 5 empties it and gives fertilizer. Every
// copy ate its own and built its own. Only the host's runs: the foods' ends cross, and the core's sweep names the level (and
// what it has gathered, in thousandths) to every player, each copy's own upd showing it. A client's harvest is the used-on
// family's (coop/props/prop_act_usedon). No verb.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/protocol.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCompostFreeze, "prop_verb_sync", L"prop_compostBucket_C", L"freezed", Declared);
constexpr int kTagCompostFreeze = 0x50565331;

constexpr const wchar_t* kCompost = L"prop_compostBucket_C";
constexpr const wchar_t* kClasses[] = {kCompost, nullptr};
constexpr uint8_t kKindCompost = 28;
constexpr uint8_t kLevelMax = 5;
constexpr int32_t kGatheredMax = 1000000;  // a bound on `accumulate` in thousandths

bool g_settled = false;

// ---- the family's table entries ----

uint8_t KindOf(void* prop) { return IsKind(prop, kCompost) ? kKindCompost : 0; }
bool OwnsKind(uint8_t kind) { return kind == kKindCompost; }

bool Read(void* prop, N::PropVerbStatePayload& p) {
    // Its level, and what it has gathered toward the next in thousandths.
    const int32_t* const lv = IntAt(prop, L"level");
    const float* const acc = FloatAt(prop, L"accumulate");
    p.flags = static_cast<uint8_t>(lv ? *lv : 0);
    p.value = acc ? static_cast<int32_t>(*acc * 1000.f) : 0;
    return true;
}

void Write(void* prop, const N::PropVerbStatePayload& p, bool /*join: upd is its look either way*/) {
    if (float* const acc = FloatAt(prop, L"accumulate")) *acc = static_cast<float>(p.value) / 1000.f;
    int32_t* const lv = IntAt(prop, L"level");
    if (!lv || *lv == p.flags) return;
    *lv = p.flags;
    Run0(prop, L"upd");
}

bool Valid(const N::PropVerbStatePayload& p) {
    return p.granted == 0 && p.flags <= kLevelMax && p.value >= 0 && p.value <= kGatheredMax;
}

// ---- the watch ----

// CLIENT: the bucket's eating and building are the host's alone.
sg::Verdict OnCompostFreezePre(const sg::Call&) {
    if (!Live()) return sg::Verdict::Run;
    ++CountsRef().refusedHere;
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowCompostFreeze, kTagCompostFreeze, &OnCompostFreezePre, nullptr},
};

void Install() {
    static bool s_installed = false;
    if (s_installed) return;
    s_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the compost bucket");
}

bool Settle() {
    if (g_settled) return true;
    g_settled = SettleWatches(kWatches, std::size(kWatches), L"the compost bucket");
    return g_settled;
}

}  // namespace

const Family kCompostBucket{.name = L"the compost bucket",
                            .classes = kClasses,
                            .kindOf = &KindOf,
                            .ownsKind = &OwnsKind,
                            .read = &Read,
                            .write = &Write,
                            .valid = &Valid,
                            .swept = true,
                            .flagsOnly = true,
                            .install = &Install,
                            .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal
