// coop/dev/skin_thumb_probe.h -- WHAT DOES A PICTURE OF A SKIN COST, DRAWN FROM THE SKIN ITSELF? (a measure, before a design)
// Row `skin_thumb_probe`: `one` is the skin the local player wears with kerfur_omega and kerfur_maid; `all` every skin the
// registry offers and the engine can load; `list` is `all` and then the kit's picture list (ui/native_screen_picture_list)
// opened with a row per skin, shot (`rig: SHOT-READY skin_thumb_list`). A host in a world. The probe clears the picture folder, asks ui/skin_thumbs to bake
// every name (the preview mannequin wears each skin, one frame passes, a 128x128 two-pass portrait is shot and written as
// <mod data>/skin_thumbs/<skin>.v<n>.<stamp>.png) and runs the bake to its end. One line per bake, from skin_thumbs:
//   skin_thumbs: baked '<name>' apply=<ms> shoot2=<ms> encode=<ms> bytes=<n>
// and one per picture, read back from its file:
//   [SKIN-THUMB] <name> bytes=<n> size=<w>x<h> lum=<0-255> alpha=<0-255>
// apply: request to worn. shoot2: both captures, both readbacks and the composite. encode: the PNG and its file. lum, alpha: the
// mean of the pixels; a picture with lum under 25 is dark.
// `rig: VERDICT skin-thumb PASS|FAIL|INVALID`: PASS when every file decodes; FAIL at once on the first picture that could not
// be made or whose file does not decode; INVALID when the world or the catalog never comes up, or the bake stalls (a bound). A
// PASS is followed by `rig: SHOT-READY skin_thumb`. DEV-ONLY, default off; it DELETES and WRITES the picture folder.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_thumb_probe {

// Once per session tick (dev_lanes::TickProbes); a latched enum read when the row is off. Game thread.
void Tick(coop::net::Session& session);

}  // namespace coop::dev::skin_thumb_probe
