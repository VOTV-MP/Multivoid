// ui/pause_players/pause_players_arm.cpp -- the one armed press of the Players page. See ui/pause_players/pause_players.h.

#include "ui/pause_players/pause_players.h"

#include <utility>

namespace ui::pause_players::detail {
namespace {

void (*g_drop)() = nullptr;

}  // namespace

void HoldArm(void (*drop)()) { g_drop = drop; }

void DropArm() {
    if (auto* const drop = std::exchange(g_drop, nullptr)) drop();
}

}  // namespace ui::pause_players::detail
