// coop/dev/skin_thumb_probe.h -- WHAT DOES A PICTURE OF A SKIN COST, DRAWN FROM THE SKIN ITSELF? (a measure, before a design)
// Row `skin_thumb_probe`: `one` is the skin the local player wears, `all` every skin the registry offers and the engine can
// load. A host in a world. For each skin the probe asks the preview mannequin (coop/player/skin_preview) to wear it, lets one
// frame pass after it does, and takes one 128x128 picture of the mannequin alone with a SceneCapture2D
// (ue_wrap/engine/scene_capture), exported to <mod data>/skin_thumbs/<skin>.png. `one` takes a second picture from the other
// capture source, <skin>_hdr.png, to see which looks right. One line per picture:
//   [SKIN-THUMB] <name> apply=<ms> capture=<ms> export=<ms> bytes=<n> path=<p> magic=<png|hdr|bmp|other>
// apply: request to worn. capture: the CaptureScene call, which queues the draw. export: the readback and the write, which
// waits for the draw. magic: what the file starts with (the export names the file as given and writes what it writes).
// `rig: VERDICT skin-thumb PASS|FAIL|INVALID`: PASS when every file exists with bytes; FAIL at once on the first that does not
// or on a skin the mannequin refused; INVALID when the world, the catalog or the mannequin never comes up (a bound). A PASS is
// followed by `rig: SHOT-READY skin_thumb`. DEV-ONLY, default off; it WRITES files and spawns a capture actor and a render target.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_thumb_probe {

// Once per session tick (dev_lanes::TickProbes); a latched enum read when the row is off. Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::skin_thumb_probe
