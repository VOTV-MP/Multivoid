// coop/creatures/creature_class.cpp -- see coop/creatures/creature_class.h.

#include "coop/creatures/creature_class.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <cstddef>

namespace coop::creature_class {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;

// The allowlist's class names as engine FNames, made once on the game thread (MakeNames).
// The flag is released after the array is written, so a worker that reads it true reads whole names.
R::FName g_allowNames[P::name::kNpcAllowlistSize] = {};
std::atomic<bool> g_allowNamed{false};

}  // namespace

void MakeNames() {
    if (g_allowNamed.load(std::memory_order_relaxed)) return;
    // [dev] gun_thief_red=own: the gun stealer is no creature, its slot left empty, so a guest's game bears its own.
    const bool ownThief = coop::config::ResolveEnum(::coop::config_registry::rows::gun_thief_red) == "own";
    for (size_t i = 0; i < P::name::kNpcAllowlistSize; ++i) {
        if (ownThief && P::name::kNpcAllowlist[i] == P::name::NpcClass_ArirGunStealer) continue;
        g_allowNames[i] = ue_wrap::fname_utils::StringToFName(P::name::kNpcAllowlist[i]);
        if (g_allowNames[i].ComparisonIndex == 0 && g_allowNames[i].Number == 0) {
            static bool said = false;
            if (!said) {
                said = true;
                UE_LOGW("creature-class: the allowlist's class names could not be made -- no class reads as a creature");
            }
            return;
        }
    }
    g_allowNamed.store(true, std::memory_order_release);
}

// A subclass-aware allowlist match by name (kerfurOmega alone has 20 subclasses): each link of the
// class chain is compared by its FName, two integers.
bool IsCreature(void* cls) {
    if (!g_allowNamed.load(std::memory_order_acquire)) return false;
    for (int hops = 0; cls && hops < 16; cls = R::SuperStructOf(cls), ++hops) {
        const R::FName& name = R::NameOf(cls);
        for (const R::FName& want : g_allowNames)
            if (name.ComparisonIndex == want.ComparisonIndex && name.Number == want.Number) return true;
    }
    return false;
}

bool IsRufus(void* actor) {
    constexpr size_t kAt = [] {
        size_t i = 0;
        while (P::name::kNpcAllowlist[i] != P::name::NpcClass_Rufus) ++i;
        return i;
    }();
    if (!actor || !g_allowNamed.load(std::memory_order_acquire)) return false;
    void* cls = R::ClassOf(actor);
    for (int hops = 0; cls && hops < 16; cls = R::SuperStructOf(cls), ++hops) {
        const R::FName& name = R::NameOf(cls);
        if (name.ComparisonIndex == g_allowNames[kAt].ComparisonIndex && name.Number == g_allowNames[kAt].Number) return true;
    }
    return false;
}

}  // namespace coop::creature_class
