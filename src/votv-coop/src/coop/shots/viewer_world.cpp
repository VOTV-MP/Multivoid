// coop/shots/viewer_world.cpp -- see coop/shots/viewer_world.h.

#include "coop/shots/viewer_world.h"

#include "coop/player/slot_count.h"

#include <array>

namespace coop::shots::viewer_world {
namespace {

std::array<uint32_t, players::kMaxPeers> g_world{1};
uint32_t g_last = 1;

}  // namespace

void NoteReady(int slot) {
    if (++g_last == 0) ++g_last;
    g_world[slot] = g_last;
}

uint32_t Of(int slot) { return g_world[slot]; }

void Left(int slot) { g_world[slot] = 0; }

void Clear() { g_world = {1}; }

}  // namespace coop::shots::viewer_world
