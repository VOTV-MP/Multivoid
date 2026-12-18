// coop/player/skin_preview.h -- LIVE in-world skin preview for the F1 skins panel.
//
// While the user is looking at the skins section, a display-only mannequin (an inert
// mainPlayer_C puppet) is spawned in front of the player's camera and the skin under the
// cursor is applied to it LIVE -- a real 3D preview that needs no preview-image assets. When
// the section closes or the menu goes, the mannequin despawns after a short grace window.
//
// Thread split (the panel renders on the render thread, the engine is game-thread):
//   Activate()  -- render thread, every frame the skins section is open, with the hovered (or
//                  current) skin name. Updates the keep-alive stamp and the pending request.
//   Tick()      -- game thread (subsystems::TickGameplay): spawn and despawn by the keep-alive
//                  stamp, apply the pending skin if it changed, and reposition the mannequin
//                  in front of the camera each tick so it follows the player.
//   OnDisconnect() -- session teardown: despawn and clear the pending request.

#pragma once

#include <string>

namespace coop::skin_preview {

// Keep-alive + skin request, under a lock: the render thread (the skins panel) and the game thread (ui/skin_thumbs, the dev
// probe) both call it. Called every frame the surface is open (idempotent). `name` is the hovered skin, or the current one
// when nothing is hovered.
void Activate(const std::string& name);

// Game thread. Drives the mannequin lifecycle + pose.
void Tick();

// Session teardown: despawn the mannequin + drop the pending request.
void OnDisconnect();

// What the mannequin wears of a skin that was asked for with Activate. Waiting: no mannequin stands yet, or its apply of this
// name has not run. Worn: the apply ran and put the skin on. Refused: it ran and the skin did not go on (the mannequin keeps
// the body it had), and is not asked again while the same name stays requested. Game thread.
enum class Wear : unsigned char { Waiting, Worn, Refused };
Wear WearOf(const std::string& name);

// The live mannequin, or null while none stands. Game thread.
void* Mannequin();

// Where the last request stands, in words: what stopped the mannequin from standing or from putting the skin on (the spawn
// refused, the class's own body has no mesh or animation, the apply refused), or that it stands and wears. A literal; for a log
// line. Game thread.
const char* WhyNot();

}  // namespace coop::skin_preview
