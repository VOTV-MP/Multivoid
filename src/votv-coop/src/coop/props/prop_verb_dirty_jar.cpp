// coop/props/prop_verb_dirty_jar.cpp -- the prop verb lane's dirty jar (prop_dirtyjar_C, and its subclasses).
//
// 0.9.0n prop_dirtyjar_C: in water it replaces itself with a clean jar (replaceProp). Every copy entered the water, so each
// client made a jar of its own; a client refuses it and the host's clean jar and the dirty one's end cross. No state and no
// verb: a watch alone.

#include "prop_verb_internal.h"  // co-located private header

#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowJarWater, "prop_verb_sync", L"prop_dirtyjar_C", L"enteredTheWater", Declared);
constexpr int kTagJarWater = 0x50565336;  // 'PVS'

bool g_installed = false;
bool g_settled = false;

// CLIENT: the jar's wash is the host's.
sg::Verdict OnRefusePre(const sg::Call&) { return Live() ? sg::Verdict::Cancel : sg::Verdict::Run; }

const Watch kWatches[] = {{&kRowJarWater, kTagJarWater, &OnRefusePre, nullptr}};

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), L"the dirty jar");
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), L"the dirty jar");
    return g_settled;
}

}  // namespace

const Family kDirtyJar{.name = L"the dirty jar", .install = &Install, .settle = &Settle};

}  // namespace coop::prop_verb_sync::internal
