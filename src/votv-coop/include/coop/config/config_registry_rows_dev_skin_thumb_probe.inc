// coop/config/config_registry_rows_dev_skin_thumb_probe.inc -- the [dev] row of the skin thumbnail probe (coop/dev/skin_thumb_probe.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_nameplate_drill.inc is, so the row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(skin_thumb_probe, "skin_thumb_probe", "dev", "off", "off|one|all|list|menu", "VOTVCOOP_SKIN_THUMB_PROBE",
    "Measure probe, and it DELETES and WRITES (the mod data folder's skin_thumbs, with capture actors and render targets given "
    "back). On a host in a world (the menu arm is the exception): the picture folder is cleared, then every skin asked for is baked by the thumbnail module (the F1 "
    "skins preview mannequin wears the skin, one frame passes, a 128x128 two-pass portrait of it alone is shot and written as a "
    "PNG). one: the skin the local player wears, kerfur_omega and kerfur_maid. all: every skin the registry offers and the "
    "engine can load. list: all, then the kit's picture list (ui/native_screen_picture_list) opened under a rect of the screen with a "
    "row per baked skin, its picture beside its name, shot with the list showing ('rig: SHOT-READY skin_thumb_list'). menu: at the MAIN MENU (its widget live, 120 frames settled; "
    "no world needed) bakes dr_kel, kerfur_omega and kerfur_maid, to learn whether the mannequin and the capture work there; it "
    "says why in the verdict when they do not (no local pawn, the spawn refused, the apply refused, a step of the shot). The module logs a 'skin_thumbs: baked' line per picture with the milliseconds the apply, the two-pass shot "
    "and the encode took; the probe logs a '[SKIN-THUMB]' line per file with its size, and the mean luminance and alpha of its "
    "pixels (0 to 255). Says 'rig: VERDICT skin-thumb PASS' when every file decodes (and, for list, the list's first row has "
    "a place on screen), then a window shot ('rig: SHOT-READY skin_thumb'), FAIL on the first picture that could not be made, INVALID when the world or the catalog never comes up or "
    "the bake stalls. A measure: it judges nothing else.")
