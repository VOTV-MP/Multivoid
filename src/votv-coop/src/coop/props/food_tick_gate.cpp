// coop/props/food_tick_gate.cpp -- see coop/props/food_tick_gate.h.

#include "coop/props/food_tick_gate.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/props/mirror_gate.h"
#include "coop/world/spawn_authority.h"  // IsActiveClientSession: the blue brain cheese's every copy on a client

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <iterator>

namespace coop::food_tick_gate {
namespace {

namespace SG = ue_wrap::script_gate;

// Every class of the foods and the snacks that declares its own ReceiveTick, from the Blueprint dumps. The foods
// (prop_food_C): the base, the cooking food (the egg under it declares none), the fish under it, the dingus, the coffee
// cup and the blue brain cheese (whose tick rolls a gore slither's spawn by the player). The other food subclasses
// declare none and run the base's body, which the first row covers. The snacks (prop_snack_C, eaten through `eat` like a
// food): only the beer declares a tick, its spill, and the wine under it inherits that body; prop_snack_C itself and
// the other snack classes declare none.
UE_FACT_FN(kRowFoodTick, "food_tick_gate", L"prop_food_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowCookingFoodTick, "food_tick_gate", L"prop_cookingFood_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowFishTick, "food_tick_gate", L"prop_fish_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowDingusTick, "food_tick_gate", L"prop_dingus_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowCoffeeCupTick, "food_tick_gate", L"prop_food_coffeeCup_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBrainCheeseTick, "food_tick_gate", L"prop_food_blueBrainCheese_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowBeerTick, "food_tick_gate", L"prop_snack_beer_C", L"ReceiveTick", Declared);

struct RowDef {
    const ue_wrap::facts::Function* row;
    const char* tag;
};
constexpr RowDef kRows[] = {
    {&kRowFoodTick,       "food.ReceiveTick"},
    {&kRowCookingFoodTick, "cookingFood.ReceiveTick"},
    {&kRowFishTick,       "fish.ReceiveTick"},
    {&kRowDingusTick,     "dingus.ReceiveTick"},
    {&kRowCoffeeCupTick,  "coffeeCup.ReceiveTick"},
    {&kRowBrainCheeseTick, "blueBrainCheese.ReceiveTick"},
    {&kRowBeerTick,       "snackBeer.ReceiveTick"},
};
constexpr int kRowCount = static_cast<int>(std::size(kRows));
constexpr int kTagBase = 0x46540000;   // 'FT', then the row

// Per row, for the log: the first refusal and each power of two, so a refused tick proves itself without a line a
// frame. Game thread, as the gate's callbacks are.
std::uint64_t g_refused[kRowCount] = {};
std::uint64_t g_ran = 0;
void* g_countedActor = nullptr;            // the drill's actor, whose refusals are counted apart
std::uint64_t g_countedRefusals = 0;
std::uint64_t g_countedRan = 0;            // the ticks of that actor that ran against the rule

// The rule (coop/props/mirror_gate): a client's own held food keeps its tick (FoodHand: the holder's food is its own); the
// other peers' copies never run theirs. The blue brain cheese's tick is the gore slither's roll alone, and it destroys the
// cheese with no test after the birth, so a client refuses every copy of it, its own hand's included.
bool Refuses(void* food, int row) {
    if (kRows[row].row == &kRowBrainCheeseTick && coop::spawn_authority::IsActiveClientSession()) return true;
    return coop::mirror_gate::IsPeerCopy(food);
}

// Dev red arm (never set): the beer's row lets its tick run, so a client's copy spills on its own.
bool BeerGateOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::beer_tick_gate_off);
    return off;
}

SG::Verdict OnRowPre(const SG::Call& call) {
    const int row = call.tag - kTagBase;
    if (row < 0 || row >= kRowCount || !Refuses(call.object, row)) return SG::Verdict::Run;
    if (kRows[row].row == &kRowBeerTick && BeerGateOff()) return SG::Verdict::Run;
    const std::uint64_t n = ++g_refused[row];
    if (call.object == g_countedActor) ++g_countedRefusals;
    if ((n & (n - 1)) == 0)
        UE_LOGI("food_tick_gate[%s]: refuse %p (call #%llu) -- the host runs the foods", kRows[row].tag, call.object,
                static_cast<unsigned long long>(n));
    return SG::Verdict::Cancel;
}

// The gate skips the post of a cancelled body, so this counts the food ticks that ran against the rule.
void OnPost(const SG::Call& call) {
    const int row = call.tag - kTagBase;
    if (row < 0 || row >= kRowCount || !Refuses(call.object, row)) return;
    ++g_ran;
    if (call.object == g_countedActor) ++g_countedRan;
}

std::atomic<bool> g_watched{false};

}  // namespace

void Install() {
    if (g_watched.exchange(true, std::memory_order_acq_rel)) return;
    int watched = 0;
    for (int i = 0; i < kRowCount; ++i) {
        if (SG::WatchName(*kRows[i].row, kTagBase + i, &OnRowPre, &OnPost)) {
            ++watched;
        } else {
            UE_LOGE("food_tick_gate: the watch on %ls::%ls did not register -- a client runs it", kRows[i].row->Class(),
                    kRows[i].row->Name());
        }
    }
    UE_LOGI("food_tick_gate: %d/%d food tick watches registered by class and name; refused on an active client "
            "session and on another slot's hand copy", watched, kRowCount);
}

void OnDisconnect() {
    const Counts c = GetCounts();
    if (c.refused != 0 || c.ran != 0)
        UE_LOGI("food_tick_gate: this session refused %llu food ticks; %llu ran against the rule",
                static_cast<unsigned long long>(c.refused), static_cast<unsigned long long>(c.ran));
    for (std::uint64_t& n : g_refused) n = 0;
    g_ran = 0;
    CountRefusalsOf(nullptr);
}

void CountRefusalsOf(void* actor) {
    g_countedActor = actor;
    g_countedRefusals = 0;
    g_countedRan = 0;
}

std::uint64_t RefusalsOfCounted() { return g_countedRefusals; }

std::uint64_t RanOfCounted() { return g_countedRan; }

Counts GetCounts() {
    Counts c;
    for (const std::uint64_t n : g_refused) c.refused += n;
    c.ran = g_ran;
    return c;
}

}  // namespace coop::food_tick_gate
