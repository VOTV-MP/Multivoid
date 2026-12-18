// coop/interactables/atv_damage_gate.cpp -- see coop/interactables/atv_damage_gate.h.

#include "coop/interactables/atv_damage_gate.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/atv_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"


namespace coop::atv_damage_gate {
namespace {

namespace SG = ue_wrap::script_gate;

// ATV_C's own bodies. The class owns all three; car1_witch_C inherits them, so a Declared row matches it too.
UE_FACT_FN(kRowAddDamage, "atv_damage_gate", L"ATV_C", L"addDamage", Declared);
UE_FACT_FN(kRowExploded, "atv_damage_gate", L"ATV_C", L"exploded", Declared);
UE_FACT_FN(kRowExplode, "atv_damage_gate", L"ATV_C", L"explode", Declared);

constexpr int kTagAddDamage = 0x41544430;  // 'ATD0'
constexpr int kTagExploded = 0x41544431;   // 'ATD1'
constexpr int kTagExplode = 0x41544432;    // 'ATD2'

enum Row { kAddDamage, kExploded, kExplode };

Counters g_counters{};

SG::Verdict Judge(Row row, const SG::Call& c) {
    // The developer red arm of the ATV health drill: no copy is a non-owner here, so the host's copy runs the damage
    // the drill's `gate` arm needs it to cancel. Resolved once.
    static const bool s_redNonowner =
        coop::config::ResolveEnum(coop::config_registry::rows::atv_health_red) == "nonowner";
    if (!s_redNonowner && coop::atv_sync::NonOwnerCopy(c.object)) {
        ++g_counters.cancelled[row];
        return SG::Verdict::Cancel;
    }
    ++g_counters.ran[row];
    return SG::Verdict::Run;
}

SG::Verdict OnAddDamagePre(const SG::Call& c) { return Judge(kAddDamage, c); }
SG::Verdict OnExplodedPre(const SG::Call& c) { return Judge(kExploded, c); }
SG::Verdict OnExplodePre(const SG::Call& c) { return Judge(kExplode, c); }

struct Hook {
    const ue_wrap::facts::Function* row;
    int                             tag;
    SG::PreFn                       pre;
    const wchar_t*                  name;
};
const Hook kTable[kRows] = {
    {&kRowAddDamage, kTagAddDamage, &OnAddDamagePre, L"addDamage"},
    {&kRowExploded, kTagExploded, &OnExplodedPre, L"exploded"},
    {&kRowExplode, kTagExplode, &OnExplodePre, L"explode"},
};

bool g_watchTried = false;

}  // namespace

// One attempt per process: a refusal is final for this game build, and a watch the gate later judges dead is said by
// the gate's own ERROR.
void Install() {
    if (g_watchTried) return;
    g_watchTried = true;
    int refused = 0;
    for (int i = 0; i < kRows; ++i) {
        if (SG::WatchName(*kTable[i].row, kTable[i].tag, kTable[i].pre, nullptr)) continue;
        ++refused;
        UE_LOGE("atv_damage_gate: the ATV_C::%ls watch was refused -- that route of an ATV's damage runs on every copy",
                kTable[i].name);
    }
    if (!refused) UE_LOGI("atv_damage_gate: the ATV_C addDamage, exploded and explode watches are registered");
}

Counters ReadCounters() { return g_counters; }

void Reset() { g_counters = Counters{}; }

}  // namespace coop::atv_damage_gate
