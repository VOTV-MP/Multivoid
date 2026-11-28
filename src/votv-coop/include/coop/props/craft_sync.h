// coop/props/craft_sync.h -- a workbench's crafting is the host's, its learned recipes every player's, its sound heard
// at the bench.
//
// A workbench's craftItem (the crafting menu's pick) destroys the ingredients in its box, spawns its results, adds the
// recipe to the save's learned list (saveSlot_C::addRecipe) and plays a 2D sound, on the machine that picked. A client's
// destroyed the ingredients for every player but made its results on its own machine alone. Now:
//   CLIENT -- its own craftItem is refused and asked of the host (CraftAsk: the bench's element id, the pick).
//   HOST   -- judges it (a workbench, the sender within 4 m, two a second) and runs the bench's own craftItem, whose
//             destroys and spawns the prop lanes carry. Its own craft runs as the game runs it.
//   RECIPES -- each recipe the host's save learns goes to every client's save slot (CraftRecipe); a joiner gets them all.
//   SOUND  -- the bench's 2D craft sound is refused on every peer; the host plays it at the bench and sends its place
//             (EventCue 142), where every client plays it too. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct CraftAskPayload;
struct CraftRecipePayload;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::craft_sync {

// The EventCue id; the cue registry's ids are append-only.
inline constexpr uint32_t kCueCraftSound = 142;   // a workbench crafted, at x, y, z

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::CraftAskPayload& p);   // HOST
void OnRecipe(const coop::net::CraftRecipePayload& p);             // CLIENT

// A client's receiver of the craft sound: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: every recipe its save has learned, to a joiner at its world-ready (coop/session/connect_replay).
void SendJoin(int slot);

void OnDisconnect();

}  // namespace coop::craft_sync
