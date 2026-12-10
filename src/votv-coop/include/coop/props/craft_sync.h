// coop/props/craft_sync.h -- a workbench's crafting is the host's, its learned recipes every player's, its sound heard
// at the bench.
//
// A workbench's craftItem (the crafting menu's pick) destroys the ingredients in its box, spawns its results, adds the
// recipe to the save's learned list (saveSlot_C::addRecipe) and plays a 2D sound, on the machine that picked. Now:
//   CLIENT -- its craftItem is refused and asked of the host (CraftAsk: the bench's element id, the pick); refused
//             outright while its link is down.
//   HOST   -- judges it (a workbench, the sender within 4 m, two a second) and runs the bench's craftItem inside the
//             asker's requester-feedback scope, so its hints reach the asker, never the host; a refused ask plays the
//             game's refusal sound for the asker; refused while that feedback's seams are not up.
//   RECIPES -- each recipe the host's save learns goes at once to every client's save (CraftRecipe), quietly: the hint
//             belongs to the player who crafted. A joiner's save has what the host knew at the capture; its whole list
//             goes again at its world-ready, for what was learned since (the pre-world gate drops live sends before).
//   SOUND  -- the bench's 2D craft sound is refused on every peer while a session runs; the host plays it at the bench
//             and sends its place (EventCue 142), where every client plays it too. Game thread.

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

// What this process has done in the session, for the craft drill (coop/dev/craft_drill): asks a client sent, crafts the
// host ran for clients, asks it refused, recipes sent and recipes learned from the host.
struct Tally {
    uint32_t asked, taken, refused, recipesSent, recipesTaken;
};
Tally Counters();

void OnDisconnect();

}  // namespace coop::craft_sync
