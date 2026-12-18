// coop/dev/skin_thumb_probe.h -- WHAT DOES A PICTURE OF A SKIN COST, DRAWN FROM THE SKIN ITSELF? (a measure, before a design)
// Row `skin_thumb_probe`: `one` is the skin the local player wears with kerfur_omega and kerfur_maid; `all` every skin the
// registry offers and the engine can load. A host in a world. For each skin the probe asks the preview mannequin
// (coop/player/skin_preview) to wear it, lets one frame pass after it does, and takes a 128x128 two-pass portrait of the
// mannequin alone, framed by its mesh's box (ue_wrap/engine/scene_capture, Shoot2), written as <mod data>/skin_thumbs/<skin>.png.
// One line per picture:
//   [SKIN-THUMB] <name> apply=<ms> shoot2=<ms> encode=<ms> bytes=<n> lum=<0-255> alpha=<0-255>
// apply: request to worn. shoot2: both captures, both readbacks and the composite. encode: the PNG and its file. lum, alpha: the
// mean of the pixels; a picture with lum under 25 is dark.
// `rig: VERDICT skin-thumb PASS|FAIL|INVALID`: PASS when every file exists with bytes; FAIL at once on the first that does not
// or on a skin the mannequin refused; INVALID when the world, the catalog or the mannequin never comes up (a bound). A PASS is
// followed by `rig: SHOT-READY skin_thumb`. DEV-ONLY, default off; it WRITES files and spawns capture actors and render targets.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_thumb_probe {

// Once per session tick (dev_lanes::TickProbes); a latched enum read when the row is off. Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::skin_thumb_probe
