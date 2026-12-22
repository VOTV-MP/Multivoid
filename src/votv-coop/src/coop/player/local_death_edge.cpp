// coop/player/local_death_edge.cpp -- see coop/player/local_death_edge.h.

#include "coop/player/local_death_edge.h"

#include "ue_wrap/core/hot_path_guard.h"

#include <algorithm>
#include <vector>

namespace coop::local_death_edge {
namespace {

std::vector<Fn> g_listeners;

}  // namespace

bool Add(Fn fn) {
    UE_ASSERT_GAME_THREAD("local_death_edge::Add");
    if (!fn) return false;
    if (std::find(g_listeners.begin(), g_listeners.end(), fn) == g_listeners.end()) g_listeners.push_back(fn);
    return true;
}

void Announce() {
    UE_ASSERT_GAME_THREAD("local_death_edge::Announce");
    for (size_t i = 0; i < g_listeners.size(); ++i) g_listeners[i]();
}

}  // namespace coop::local_death_edge
