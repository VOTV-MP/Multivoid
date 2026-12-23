// coop/config/config_registry_rows_dev_nameplate_probe.inc -- the [dev] rows of the nameplate probe (coop/dev/nameplate_probe.h)
// and of the red arm of what it judges. Included by config_registry_rows_dev_siblings.inc at its end, as
// _dev_browser_filter.inc is, so each row keeps its place in every expansion of the list. The entry forms are
// config_registry_rows.inc's.

CFG_ENUM(nameplate_probe, "nameplate_probe", "dev", "off", "off|glyphs|cost|fallback", "VOTVCOOP_NAMEPLATE_PROBE",
    "Measure probe, and it WRITES (widgets, spawned objects, the frame limit and vsync it gives back). glyphs: solo at the "
    "main menu, adds one panel to the viewport with a row per script (Latin, Cyrillic, Greek, Arabic, Hebrew, Thai, CJK, Hangul, "
    "Kana, Devanagari, an emoji), each nick drawn in the game's font_ui and in Roboto; it logs each row's text, font and drawn "
    "size, takes a screenshot and removes the panel. cost: a host in a world; with the frame clock uncapped it reads the "
    "mean and 95th-percentile frame time over 600 presented frames, after a 60-frame settle, with no plates, with 1, 4 and 8 "
    "screen-space UMG plates (placed every frame at the projection of a world point), with 1, 4 and 8 world-space "
    "UWidgetComponent plates, and with no plates again; each world plate is logged with its render target, blend mode and "
    "draw size. Says `rig: VERDICT nameplate-probe PASS` once it has run, INVALID when it could not, when the frame stayed "
    "at 60 fps with the cap lifted, or when a world plate did not draw. fallback: solo at the main menu, builds a UFont at run "
    "time (the game's font_ui faces plus one sub-typeface per script group, each pointing at a Windows font file by path) and "
    "draws the glyph rows in font_ui, that font and Roboto, with a screenshot. A measure: it judges nothing else.")
CFG_FLAG(font_letters_off, "font_letters_off", "dev", false, "VOTVCOOP_FONT_LETTERS_OFF",
    "Developer red arm: the letters the game's fonts lack are not written into them (ue_wrap/engine/font_letters), so they "
    "draw as boxes.")
