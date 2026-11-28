// coop/props/craft_sync.h -- a workbench's crafting is the host's.
//
// A workbench (prop_workbench_C) crafts through its own craftItem(result), which the crafting menu's pick runs on the
// picking player's machine: its Update reads the props in its box, the recipe's ingredients are destroyed, its results
// spawned, the recipe added to the save's learned list and a sound played. A client's run destroyed the ingredients for
// every player (a client's destroy crosses) but spawned the results on its own machine alone (a client's spawn of a
// shared prop never reaches the host), so the client's crafts were lost to the world. Now, on CraftAsk:
//   CLIENT -- its own craftItem is refused; it asks the host (the bench by its element id, the menu's pick) and plays
//             the craft sound for its own player.
//   HOST   -- judges it (a workbench, the sender's body within 4 m of it, two a second) and runs the bench's own
//             craftItem on its copy: the ingredients on the host's bench go, the results come, and the prop lanes carry
//             both to every player; the host's save learns the recipe. Its own craft runs as the game runs it.
// Game thread.

#pragma once

namespace coop::net {
class Session;
struct CraftAskPayload;
}  // namespace coop::net

namespace coop::craft_sync {

void Install(coop::net::Session* session);
void Tick();

void OnAsk(int senderSlot, const coop::net::CraftAskPayload& p);  // HOST

void OnDisconnect();

}  // namespace coop::craft_sync
