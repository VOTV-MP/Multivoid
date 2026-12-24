// coop/dev/mod_settings_drill.h -- [dev] the drill of the mod's settings section in the game's own Settings screen.
// Ini mod_settings_drill=menu (VOTVCOOP_DEV_MOD_SETTINGS_DRILL), solo at the main menu, with drill_cursor on: opens the screen through
// the main menu's own Settings handler and presses with posted mouse messages (coop/dev/posted_click). Leg 1, change and Apply: one
// row of each kind (check, slider, combo, text) is changed, then Apply; PASS when the config holds each value, each Subscribe fired and
// the game's settingsCopy stayed byte-identical. Leg 2, Back: PASS when the ini keeps the old value and the next open shows it. Leg 3,
// Reset: PASS when check, slider and combo read their defaults and the text row keeps what was typed. `rig: VERDICT mod-settings`.
// pause (in a world): presses the pause menu's Settings, `rig: VERDICT mod-settings-pause`, PASS when the ui_settings_C shown took the
// sections. binds, binds_pause (mod_settings_drill_binds.cpp): `rig: VERDICT mod-settings-binds`; reds: back (leg 2), binds, escape, owned.
// profile (mod_settings_drill_profile.cpp): the Profile section's skin pictures, skin and name colour picks, Apply, Reset and Back, `rig:
// VERDICT mod-settings-profile`; its red, mod_settings_profile_red, is 1 (FAIL at Apply) or 2 (FAIL at the area's header fold).
// headers (mod_settings_drill_headers.cpp): the headers and the rows' order, `rig: VERDICT mod-settings-headers (language <tag>)`;
// reds: headers, act_staged, meter_always. pictures (same file): `mod-settings-pictures`. nameplates (.._nameplates.cpp):
// `mod-settings-nameplates`. menuline (.._menuline.cpp): multiplayer_menu_off on, `mod-settings-menuline`. server
// (.._server.cpp): the host's rows at a host and a client, `mod-settings-server`; its red, server, keeps the state function off.
// guestrules (.._guestrules*.cpp): `mod-settings-guestrules`; reds guest_rules_own_write, cheats_switch_wildcard,
// guest_rules_budget.
#pragma once

namespace coop::net { class Session; }

namespace coop::dev::mod_settings_drill {

// Once per pump frame tail (menu and world alike): steps the drill; `session` is the process's, null with none. A latched read when
// the row is off. Game thread.
void OnFrameTail(coop::net::Session* session);

// A session milestone (coop/session/rig_ready.h, called from its Say): the server arm sends its Escape only after `hosting` at the
// host and `joined` at a client. The host's half changes the sleep row and the voice range and puts them back before its
// last line, so the rig launches the client after it: --client-after "server: HOST HALF DONE". The client does not exist until
// the host's half is over, and no later host step can reach it. Game thread.
void OnMilestone(const char* milestone);

// The menuline arm's red (a probe, exempt from RULE 2): true while that arm and mod_settings_drill_red=menuline are set.
// multiplayer_menu::Init then returns at boot while the row hides the line, as it did before the row gated the line alone.
bool OldBootReturn();

// The menuline arm's second red (a probe, exempt from RULE 2): true while that arm and mod_settings_drill_red=thanks are set.
// ui::thanks_roll then keeps the roll shown under ui.hide_thanks.
bool ThanksRollKept();

}  // namespace coop::dev::mod_settings_drill
