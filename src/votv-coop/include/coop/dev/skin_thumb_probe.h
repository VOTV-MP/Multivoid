// coop/dev/skin_thumb_probe.h -- WHAT DOES A PICTURE OF A SKIN COST, DRAWN FROM THE SKIN ITSELF? (a measure, before a design)
// Row `skin_thumb_probe`: `one` is the skin the local player wears with kerfur_omega and kerfur_maid; `all` every skin the
// registry offers and the engine can load; `list` is `all` and then the kit's picture list (ui/native_screen_picture_list)
// opened with a row per skin, shot (`rig: SHOT-READY skin_thumb_list`). Those run on a host in a world. `menu` bakes dr_kel,
// kerfur_omega and kerfur_maid at the MAIN MENU (the menu widget live, 120 frames settled) to learn whether the mannequin and
// the capture work in the menu world, and says why when they do not.
// `paused` bakes the skins of `one` on a host alone whose game is paused, as the pause menu leaves it; `paused_red` is that arm
// with the mannequin taking no pose in a paused game.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::skin_thumb_probe {

// The probe clears the picture folder, asks ui/skin_thumbs to bake every name and runs the bake to its end. One line per bake,
// from skin_thumbs, and one per picture, read back from its file:
//   skin_thumbs: baked '<name>' apply=<ms> shot=<ms> encode=<ms> bytes=<n>
//   [SKIN-THUMB] <name> bytes=<n> size=<w>x<h> lum=<0-255> alpha=<0-255>
// `rig: VERDICT skin-thumb PASS|FAIL|INVALID`: PASS when every file decodes and every head looked out of its picture; FAIL at
// once on the first picture that could not be made (with the reason skin_thumbs gives) or whose head did not;
// INVALID when the world, the menu or the catalog never comes up, or the bake stalls (a bound; the line names what the preview
// says is in the way). A PASS is followed by `rig: SHOT-READY`.
// DEV-ONLY, default off; it DELETES and WRITES the picture folder.

// Once per session tick (dev_lanes::TickProbes); a latched enum read when the row is off. Game thread.
void Tick(coop::net::Session& session);

// Once per frame pump (harness/pump), world or none: the `menu` arm. Game thread.
void TickMenu();

// The red of the paused arm: the preview's mannequin is left without its poses in a paused game. A latched read. Game thread.
bool StaysPaused();

}  // namespace coop::dev::skin_thumb_probe
