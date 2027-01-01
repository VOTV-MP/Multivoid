// coop/props/module_hand.cpp -- see coop/props/module_hand.h.

#include "coop/props/module_hand.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/phys_mods.h"

#include <vector>

namespace coop::module_hand {
namespace {

namespace PM = ue_wrap::phys_mods;
namespace R  = ue_wrap::reflection;

std::vector<ue_wrap::CachedObjRef> g_clients;  // the modules a client moved last; game thread

bool IsModule(void* actor) {
    return actor && PM::EnsureResolved() && PM::IsModuleClass(R::ClassOf(actor));
}

// A write's sweep: the modules that are gone, and `actor`.
void Drop(const void* actor) {
    std::erase_if(g_clients, [actor](const ue_wrap::CachedObjRef& r) { return r.Raw() == actor || !r.Alive(); });
}

}  // namespace

void NoteClient(void* actor) {
    UE_ASSERT_GAME_THREAD("module_hand::NoteClient");
    if (!IsModule(actor)) return;
    Drop(actor);
    g_clients.emplace_back().Set(actor);
}

void NoteHost(void* actor) {
    UE_ASSERT_GAME_THREAD("module_hand::NoteHost");
    // [dev] the desk blast drill's red: what the host takes up stays the client's.
    static const bool s_keep = coop::config::ResolveFlag(coop::config_registry::rows::module_hand_keep);
    if (s_keep || !IsModule(actor)) return;
    Drop(actor);
}

bool ClientMovedLast(void* actor) {
    UE_ASSERT_GAME_THREAD("module_hand::ClientMovedLast");
    for (const ue_wrap::CachedObjRef& r : g_clients)
        if (r.Is(actor)) return true;
    return false;
}

void Clear() {
    UE_ASSERT_GAME_THREAD("module_hand::Clear");
    g_clients.clear();
}

}  // namespace coop::module_hand
