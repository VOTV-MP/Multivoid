// coop/dev/skin_thumb_probe.h -- WHAT DOES A PICTURE OF A SKIN COST, DRAWN FROM THE SKIN ITSELF? (a measure, before a design)
// A skin's thumbnail could be a file shipped with the skin, or a picture the game draws of the skin on the preview
// mannequin (coop/player/skin_preview). This probe measures the second. Row `skin_thumb_probe`:
//   one  the skin the local player wears;
//   all  every skin the registry offers and the engine can load, one at a time.
// A host in a world. For each skin the probe asks the preview for the skin, waits until the mannequin wears it, lets one
// frame pass, stands a SceneCapture2D (ue_wrap/engine/scene_capture) in front of the mannequin, takes one 128x128 picture of
// it alone and exports the render target to <mod data>/skin_thumbs/<skin>.png. With `one` it takes a second picture of the same
// skin from the other capture source, as <skin>_hdr.png, to see which one looks right.
// One line per picture:
//   [SKIN-THUMB] <name> apply=<ms> capture=<ms> export=<ms> bytes=<n> path=<p> magic=<png|hdr|bmp|other>
// apply is the time from the request to the mannequin wearing the skin; capture is the CaptureScene call, which queues the draw;
// export is the render target's readback and write, which waits for the draw. magic is what the file starts with: the engine's
// export function names the file as given and writes what it writes.
// It ends on `rig: VERDICT skin-thumb PASS|FAIL|INVALID`: PASS when every picture's file exists with bytes; FAIL at once on the
// first that does not, or on a skin the mannequin refused; INVALID when the world, the catalog or the mannequin never comes up
// (a bound). A PASS is followed by `rig: SHOT-READY skin_thumb`, a window shot with the mannequin in view. DEV-ONLY, default off;
// it WRITES files and spawns a capture actor and a render target, both given back.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_thumb_probe {

// Once per session tick (dev_lanes::TickProbes); a latched enum read when the row is off. Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::skin_thumb_probe
