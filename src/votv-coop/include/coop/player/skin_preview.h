// coop/player/skin_preview.h -- the display-only mannequin a skin's picture is shot from.
//
// While a surface asks for a skin (ui/skin_thumbs baking a picture, the dev probe), an inert
// mainPlayer_C puppet is spawned in front of the player's camera and the skin is applied to it.
// When nothing asks any more, the mannequin despawns after a short grace window.
//
// All calls are on the game thread:
//   Activate()  -- the asker, every tick it needs the mannequin, with the skin name. Updates the
//                  keep-alive stamp and the pending request.
//   Tick()      -- spawn and despawn by the keep-alive stamp, apply the pending skin if it
//                  changed, and reposition the mannequin in front of the camera each tick so it
//                  follows the player (the Profile section's tick, in every world).
//   OnDisconnect() -- session teardown: despawn and clear the pending request.

#pragma once

#include <string>

namespace coop::skin_preview {

// Keep-alive + skin request. Called every tick the asker needs the mannequin (idempotent).
void Activate(const std::string& name);

// Game thread. Drives the mannequin lifecycle + pose.
void Tick();

// Session teardown: despawn the mannequin + drop the pending request.
void OnDisconnect();

// What the mannequin wears of a skin that was asked for with Activate. Waiting: no mannequin stands yet, or its apply of this
// name has not run. Worn: the apply ran and put the skin on. Refused: it ran and the skin did not go on (the mannequin keeps
// the body it had) or the mannequin's spawn was refused for this request, and is not asked again while the same name stays
// requested. Game thread.
enum class Wear : unsigned char { Waiting, Worn, Refused };
Wear WearOf(const std::string& name);

// The live mannequin, or null while none stands. Game thread.
void* Mannequin();

// How far, in degrees, the mannequin's head still is from looking straight ahead, where Tick turns it and where a picture is
// taken from. False while it cannot be read (no mannequin, a body without the look). Game thread.
bool HeadOffDeg(float& outDeg);

// Where the last request stands, in words: what stopped the mannequin from standing or from putting the skin on (the spawn
// refused, the class's own body has no mesh or animation, the apply refused), or that it stands and wears. A literal; for a log
// line. Game thread.
const char* WhyNot();

}  // namespace coop::skin_preview
