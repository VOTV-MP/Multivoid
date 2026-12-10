// coop/world/salt_rocket_ignite.cpp -- see coop/world/salt_rocket_ignite.h.

#include "coop/world/salt_rocket_ignite.h"

#include "coop/props/prop_act_fire_ask.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::salt_rocket_ignite {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowAttempt, "salt_rocket", L"prop_saltrocket_C", L"attemptIgnite", Declared);
constexpr int kTagAttempt = 0x53524154;  // 'SRAT'

bool g_registered = false;

// The salt rocket class and the listing it was found under (ObjectIndex ClassListingId): a class unloaded and loaded
// again answers a new listing, so a stale pointer is looked up again and never read through.
void*    g_rocketClass = nullptr;
uint64_t g_rocketListing = 0;

// On an active client session the rocket's attempt does not run: the host performs the light, as the rocket's fuse and thrust
// run on its copy alone. The call is the same ask as `ignite`'s, with the rocket's own verb.
sg::Verdict OnAttemptPre(const sg::Call& c) {
    return coop::prop_act_fire_ask::AskLight(c, 0, /*always=*/true) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

}  // namespace

void Install() {
    if (g_registered) return;
    g_registered = true;
    if (!sg::WatchName(kRowAttempt, kTagAttempt, &OnAttemptPre, nullptr))
        UE_LOGE("salt_rocket_ignite: the script-body gate refused the watch on prop_saltrocket_C::attemptIgnite -- a client's "
                "attempt on a rocket stays its own");
}

bool IsRocket(void* obj) {
    if (!obj) return false;
    // A class held across ticks stands only while its listing does; a null or stale one is looked up again.
    if (!g_rocketClass || OI::ClassListingId(g_rocketClass) != g_rocketListing) {
        g_rocketClass = OI::ClassByName(L"prop_saltrocket_C");
        g_rocketListing = g_rocketClass ? OI::ClassListingId(g_rocketClass) : 0;
    }
    return g_rocketClass && R::ClassOf(obj) == g_rocketClass;
}

void OnWorldChange() {
    g_rocketClass = nullptr;
    g_rocketListing = 0;
}

}  // namespace coop::salt_rocket_ignite
