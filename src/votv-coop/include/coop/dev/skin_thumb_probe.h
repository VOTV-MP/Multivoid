// coop/dev/skin_thumb_probe.h -- WHAT DOES A PICTURE OF A SKIN COST, DRAWN FROM THE SKIN ITSELF? (a measure, before a design)
// Row `skin_thumb_probe`: `one` is the skin the local player wears with kerfur_omega and kerfur_maid, each in three capture
// modes (<skin>__base: the albedo; __unlit: Lighting off and a manual exposure; __nopp: Lighting and PostProcessing off);
// `all` every skin the registry offers and the engine can load, Lighting off. A host in a world. For each skin the probe asks
// the preview mannequin (coop/player/skin_preview) to wear it, lets one frame pass after it does, and takes 128x128 portraits
// of the mannequin alone, framed by its mesh's box, one mode a tick, each with a SceneCapture2D of its own set up before it
// registers (ue_wrap/engine/scene_capture), exported to <mod data>/skin_thumbs/. One line per picture:
//   [SKIN-THUMB] <name> apply=<ms> capture=<ms> export=<ms> bytes=<n> path=<p> magic=<png|hdr|bmp|other> lum=<0-255> alpha=<0-255>
// apply: request to worn. capture: the CaptureScene call, which queues the draw. export: the readback and the write, which
// waits for the draw. magic: what the file starts with. lum, alpha: the mean of the exported pixels, read back from the file;
// a picture with lum under 25 is dark.
// `rig: VERDICT skin-thumb PASS|FAIL|INVALID`: PASS when every file exists with bytes; FAIL at once on the first that does not
// or on a skin the mannequin refused; INVALID when the world, the catalog or the mannequin never comes up (a bound). A PASS is
// followed by `rig: SHOT-READY skin_thumb`. DEV-ONLY, default off; it WRITES files and spawns a capture actor and a render target.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_thumb_probe {

// Once per session tick (dev_lanes::TickProbes); a latched enum read when the row is off. Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::skin_thumb_probe
