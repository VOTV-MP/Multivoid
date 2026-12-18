// coop/config/config_registry_rows_dev_skin_thumb_probe.inc -- the [dev] row of the skin thumbnail probe (coop/dev/skin_thumb_probe.h).
// Included by config_registry_rows_dev_siblings.inc at its end, as _dev_nameplate_drill.inc is, so the row keeps its place in
// every expansion of the list. The entry forms are config_registry_rows.inc's.

CFG_ENUM(skin_thumb_probe, "skin_thumb_probe", "dev", "off", "off|one|all", "VOTVCOOP_SKIN_THUMB_PROBE",
    "Measure probe, and it WRITES (files, a capture actor and a render target, both given back). A host in a world: for each skin "
    "it asks the F1 skins preview mannequin to wear the skin, waits until it does, lets one frame pass and takes one 128x128 "
    "portrait of the mannequin alone with a SceneCapture2D, exporting the render target to <mod data>/skin_thumbs/. "
    "one: the skin the local player wears, kerfur_omega and kerfur_maid, each in three capture modes (<skin>__base: the albedo "
    "from the GBuffer; <skin>__unlit: Lighting off and a manual exposure; <skin>__nopp: Lighting and PostProcessing off), with "
    "the show flags read back from the engine logged for each; one mode a tick, each with a capture actor of its own, set up "
    "before it registers. all: "
    "every skin the registry offers and the engine can load, one at a time, Lighting off (<skin>.png). It logs one '[SKIN-THUMB]' line per picture with the "
    "milliseconds the apply, the capture call and the export took, the file's size, what the file starts with, and the mean "
    "luminance and alpha of its pixels (0 to 255). Says 'rig: "
    "VERDICT skin-thumb PASS' when every file exists with bytes (then a window shot, 'rig: SHOT-READY skin_thumb'), FAIL on the "
    "first that does not or on a skin the mannequin refused, INVALID when the world, the catalog or the mannequin never comes up. "
    "A measure: it judges nothing else.")
