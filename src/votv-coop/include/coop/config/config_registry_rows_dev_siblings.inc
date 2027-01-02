// coop/config/config_registry_rows_dev_siblings.inc -- the [dev] section's trailing run of sibling row files, one include each,
// moved out of config_registry_rows_dev.inc so that file stays under the size cap. Included once, at the end of that
// file, so every row keeps its place in every expansion of the list. New sibling files are added at the end of this one.

// The prop key index's probes: their own file, one concept, included as _dev_probes.inc is above.
#include "coop/config/config_registry_rows_dev_key_index.inc"
// The permissions and action-log selftests' red arms: their own file, one concept, included as
// _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_selftest.inc"
// The explosion lane's drill, birth line and selftest red arms: their own file, as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_explosion.inc"
// The Geom Octa lane's drill and red arm: their own file, one concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_octa.inc"
// The fire lane's drill: its own file, one concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_fire.inc"
// The cord lane's drill: its own file, one concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_cord.inc"
// The coffee lane's drill and red arm: their own file, one concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_coffee.inc"
// The pile deferral drill's row: its own file, one concept, included as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_pile.inc"
// The ATV lane's rows (its probe, corrector arm, spawn drill, health drill): their own file, as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_atv.inc"
// The server boxes' drills (the repair and its pay, the upgrade install): their own file, one concept, included
// as _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_server.inc"
// The puppet-identity arc's selftests and drill (PI-1, PI-2, PI-3): their own file, one concept, included as
// _dev_port.inc is above.
#include "coop/config/config_registry_rows_dev_pi.inc"
// The NPC-spawner arc's native-spawn probe (NB): the same shape, the last rows of the list.
#include "coop/config/config_registry_rows_dev_nb.inc"
// The ambient drills' red arms: their own file, one concept, included as _dev_nb.inc is above.
#include "coop/config/config_registry_rows_dev_ambient.inc"

// The cremator probe's and lever lane's rows: their own file, one concept, included as _dev_nb.inc is above.
#include "coop/config/config_registry_rows_dev_cremator.inc"
// The cremator's fuel lane: its red arms, their own file, one concept.
#include "coop/config/config_registry_rows_dev_cremator_fuel.inc"

// The woodchipper lane's drill and red arms: their own file, one concept, included as _dev_cremator.inc is above.
#include "coop/config/config_registry_rows_dev_woodchipper.inc"
// The world-sound lane's drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_world_sound.inc"
// The sound relay's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_sound_relay.inc"
// The prop-properties tool's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_prop_props.inc"
// The held item's record drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hand_record.inc"
#include "coop/config/config_registry_rows_dev_hand_copy.inc"
// The held-subclass arms' red: its own file, one concept.
#include "coop/config/config_registry_rows_dev_held_class.inc"
// The disc drills' rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_disc.inc"
// The equipment drill's rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_equip.inc"
// The drone hover drill's bump arm and red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_drone.inc"
// The video camera hint drill and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_vidcam.inc"
// The nightmare lane's drill, staging and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_nightmare.inc"
// The level-visit lane's drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_level_visit.inc"
// The cover drill's rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_cover.inc"
// The cargo lift drill's rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_cargo_lift.inc"
// The ambient UFOs' drill and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_ufo.inc"
// The killer wisp hunt's drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_wisp_hunt.inc"
// The coloured wisps' drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_wisp.inc"
// The creature births' drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_births.inc"
// The census of what creatures show: its own file, one concept.
#include "coop/config/config_registry_rows_dev_show_census.inc"
// The creature shows' drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_show_drill.inc"
// The black orb's drill and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_orb.inc"
// The earth teleport's sky drill and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_sky_tp.inc"
// The robot cleaner's drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_roomba.inc"
// The drive box drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_drive_box.inc"
// The remote player's footsteps: the ground line, the crouch drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_footsteps.inc"
#include "coop/config/config_registry_rows_dev_flood.inc"  // the basement flood's drill and red arms: their own file
#include "coop/config/config_registry_rows_dev_basedmove.inc"
#include "coop/config/config_registry_rows_dev_drive_deny.inc"  // the drive deny drill and its red arm: their own file
#include "coop/config/config_registry_rows_dev_roach.inc"  // the roach drill and its red arms: their own file
#include "coop/config/config_registry_rows_dev_a1.inc"  // the a1 drill and its red arms: their own file
// The placed radio and TV drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_media.inc"
#include "coop/config/config_registry_rows_dev_fieldmask.inc"  // the record field-mask drill and its two red arms: their own file
#include "coop/config/config_registry_rows_dev_soltomia.inc"  // the garage Soltomia's red arms: their own file
// The light and hot plate switch drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_switch.inc"
// The custom picture drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_picture.inc"
// The event cue drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_event_cue.inc"
// The puppet gravity gun drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_puppet_gravgun.inc"
// The metal detector drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_detector.inc"
// The butter churn drill's red arms and its knob: their own file, one concept.
#include "coop/config/config_registry_rows_dev_churn.inc"
// The resting creature's drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_npc_rest.inc"
// The creature copies' pace drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_npc_pace.inc"
// The battery charger drill, the guest's second life and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_charger.inc"
// The drill of a prop placed again within one round trip and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_placed_end.inc"
// The drill of the takes a guest's asks never get an answer to: its own file, one concept.
#include "coop/config/config_registry_rows_dev_ask_stuck.inc"
// The snowman drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_snowman.inc"
// The state families' drill red arms (the treasure chest, the bee box): their own file, one concept.
#include "coop/config/config_registry_rows_dev_prop_act_verb.inc"
#include "coop/config/config_registry_rows_dev_printer.inc"  // the 3D printer lane's model seam and its stand-in red arm: their own file

// The director stuck watchdog's drill knob and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_director.inc"
// The bulk transfer's drill, its misbehaving sender and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_bulk.inc"
// The bulk record drill and its red arms (a record or contents past the blob ceiling): their own file, one concept.
#include "coop/config/config_registry_rows_dev_bulk_record.inc"
// The vending machine lane's drill red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_vending.inc"
// The shot mechanism's red arms (the host's judge and the receive boundary): their own file, one concept.
#include "coop/config/config_registry_rows_dev_shots.inc"
// The claims base's drill, its end trigger and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_claims.inc"
// The holidays drill and its two red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_holidays.inc"
// The object-content lane's drill rows (the hostile arm, the cap knob and the red arms): their own file, one concept.
#include "coop/config/config_registry_rows_dev_content.inc"
// The fallen peer's body: the anatomical limits of its physics asset's joints: their own file, one concept.
#include "coop/config/config_registry_rows_dev_ragdoll.inc"
// The fallen peer's drill: its arm and eleven red knobs: their own file, one concept.
#include "coop/config/config_registry_rows_dev_ragdoll_drill.inc"
// The fire drill's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_prop_act_fire.inc"
// The prop health drill, its arms and its two red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_prop_health.inc"
// The families ported from the prop verb lane onto prop_act, their drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_prop_act_port.inc"
// The save kit selftest and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_save_kit.inc"
// The save backups selftest and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_save_backups.inc"
// The world-kind probe's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_world_kind.inc"
// The object index's class-callback probe and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_object_index.inc"
// The walking pyramid's drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_pyramid.inc"
// The class-load probe's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_class_load.inc"
// The class-ready drill's rows: its own file, one concept.
#include "coop/config/config_registry_rows_dev_class_ready.inc"
// The slot reuse drill's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_slot_reuse.inc"
// The server browser filter drill's red row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_browser_filter.inc"
// The Join a game button's click drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_multiplayer_click.inc"
// The native text box drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_text_field.inc"
// The nameplate probe's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_nameplate_probe.inc"
// The nameplate drill's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_nameplate_drill.inc"
// The skin thumbnail probe's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_skin_thumb_probe.inc"
// The mod-settings drill's profile arm red: its own file, one concept.
#include "coop/config/config_registry_rows_dev_mod_settings_profile.inc"
// The widget event probe's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_widget_event_probe.inc"
// The direct-join password drill's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_direct_password.inc"
// The lobby-facts drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_lobby_facts.inc"
// The solo tilde drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_solo_tilde.inc"
// The env host's visibility row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_env_host.inc"
// The host-start probe and its slot: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hs_drill.inc"
// The offline drill's rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_offline.inc"
// The join-by-code hand-off rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_join_code.inc"
// The Players page drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_pause_players.inc"
// The hint feed drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hint_feed.inc"
// The native dialog drill's row and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_native_dialog.inc"
// The settings check drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_settings_check.inc"
// The turn-on drill's rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_turn_on.inc"
// The host's join code state and its drill: their own file, one concept.
#include "coop/config/config_registry_rows_dev_host_code.inc"
// The network stats drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_netstats.inc"
// The voice lines drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_voice_lines.inc"
// The build place drill's rows and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_build_place.inc"
// The other-mods drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_mods.inc"
// The rules window drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_world_rules.inc"
#include "coop/config/config_registry_rows_dev_ping.inc"
// The report window drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_report_window.inc"
// The Players page's Custom content button drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_content_button.inc"
// The voice keys' drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_voice_keys.inc"
// The Tools window drill and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_host_tools.inc"
// The menu key drill in the main menu and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_menu_key.inc"
// The drill of the rebindable keys and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_keys.inc"
// The hurt tint drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hurt_tint.inc"
// The object labels' layer rows, drill and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_object_labels.inc"
// The mute drill, its reds and its second life: their own file, one concept.
#include "coop/config/config_registry_rows_dev_mute.inc"
// The present hook's red row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_presented_frame.inc"
// The game's-language probe and drill: their own file, one concept.
#include "coop/config/config_registry_rows_dev_language.inc"
// The Cookier drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_cookier.inc"
// The body saucer's falling body: its own file, one concept.
#include "coop/config/config_registry_rows_dev_fallbody.inc"
// The kerfus possessor drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_possessor.inc"
// The radio rule drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_radio_rule.inc"
// The main desk's visitors drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_visit.inc"
// The carried drill and the life of its client: their own file, one concept.
#include "coop/config/config_registry_rows_dev_carried.inc"
// The key's drill arm: its own file, one concept.
#include "coop/config/config_registry_rows_dev_identity.inc"
// The helper drill's rows: its own file, one concept, included as _dev_pile.inc is above.
#include "coop/config/config_registry_rows_dev_helper.inc"
// The bunkhouse door drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_child_prop.inc"
// The engine holes drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_engine_holes.inc"
// The tick probe and its two rows: their own file, one concept.
#include "coop/config/config_registry_rows_dev_tick_probe.inc"
// The red of the frame's phase scopes: its own file, one concept.
#include "coop/config/config_registry_rows_dev_frame.inc"
// The reds of the screen after a revive, its fade and its game-over sequence: their own file, one concept.
#include "coop/config/config_registry_rows_dev_death_fade.inc"
// The backup skin's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_backup_skin.inc"
// The servers' respawn drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_dish_server.inc"
// The four creature rows' drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_rows.inc"
// The /save command's row: its own file, one concept.
#include "coop/config/config_registry_rows_dev_spots.inc"
// The away mark's drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_away.inc"
// The drill of a password changed while the game runs, and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_access.inc"
// The skin list drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_skin_list_drill.inc"
// The living Erie's drill and red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_erie.inc"
// The drill of the state lanes told by the game's own events: its own file, one concept.
#include "coop/config/config_registry_rows_dev_state_events.inc"
// What custom skins cost: its drill and red, their own file, one concept.
#include "coop/config/config_registry_rows_dev_skin_load.inc"
// A player's own skin files: the drill and its reds, their own file, one concept.
#include "coop/config/config_registry_rows_dev_own_skin.inc"
// A model file made into a skin: the drill and its reds, their own file, one concept.
#include "coop/config/config_registry_rows_dev_skin_import.inc"
// The Skins screen: its drill and reds, their own file, one concept.
#include "coop/config/config_registry_rows_dev_skins_screen.inc"
// The drill of that screen's tab "Model catalog", and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_catalog_drill.inc"
// The drill of the folder of the player's files, and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_data_place.inc"
// The Skins screen's tab "Convert a model": its drill and reds, their own file, one concept.
#include "coop/config/config_registry_rows_dev_skins_convert.inc"
// The skin file a server gives out: the drill and its reds, their own file, one concept.
#include "coop/config/config_registry_rows_dev_server_skin.inc"
// The dead player's body drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_dead_body.inc"
// The vacuum drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_vacuum.inc"
// The drill of the sound device ids kept for the game: its own file, one concept.
#include "coop/config/config_registry_rows_dev_sound_devices.inc"
// The lightning rod drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_rod_strike.inc"
// The drill of the Arirals' reputation and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_arir_rep.inc"
// The drill of the ends the engine tells four lanes, and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_ends.inc"
// The drill of the game-over sequence a revive ends: its own file, one concept.
#include "coop/config/config_registry_rows_dev_gameover_drill.inc"
// Wolfgang's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_wolfgang.inc"
// The murder kerfur's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_murderfur.inc"
// The drill of the props that end themselves: its own file, one concept.
#include "coop/config/config_registry_rows_dev_self_end.inc"
// The Gray's and the scout ball's drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_gray_ball.inc"
// The Firetank's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_firetank.inc"
// The long half of the selftest of where a player's files lie.
CFG_FLAG(place_walks, "place_walks", "dev", false, "VOTVCOOP_PLACE_WALKS",
    "Developer check of the player's chosen folders: the boot selftest also stops a change of place at every write and "
    "starts a second game beside each one, on scratch folders. Tens of seconds at boot, in a rig's game only.")
// The break blast drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_break_blast.inc"
// The drill of the sounds of a guest's acts on the host, and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_guest_act_sound.inc"
// The ghost car's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_ghost_car.inc"
// The wires' drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_wire.inc"
// The saucer drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_dropper.inc"
// The madness event's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_madness.inc"
// The model catalog's stand-in address: its own file, one concept.
#include "coop/config/config_registry_rows_dev_catalog.inc"
// The poo drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_poo.inc"
// The floppy fill drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_floppy.inc"
// The jointed damage drill and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_jointed.inc"
// The open container drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_open_container.inc"
// The drill of guests' stored inventories beside the host's saves: its own file, one concept.
#include "coop/config/config_registry_rows_dev_guest_sets.inc"
// The drill of a skin's body and the sounds behind it, and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_skin_muffle.inc"
// The goose drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_goose.inc"
// The chair drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_chair.inc"
// The drill of the hung strings of lights and the lane's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_light_string.inc"
// The drill of what a story event plays on a guest: its own file, one concept.
#include "coop/config/config_registry_rows_dev_story.inc"
// The drill of the Easter event: its own file, one concept.
#include "coop/config/config_registry_rows_dev_easter.inc"
// The drill of a name changed during a session, and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_rename.inc"
// The ATV wash drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_atv_wash.inc"
// The wheel wash drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_wheel_wash.inc"
// The fixture wash drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_fixture_wash.inc"
// The soap drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_soap.inc"
// The join pose drill and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_join_pose.inc"
// The flesh rain drill and its red: their own file, one concept.
#include "coop/config/config_registry_rows_dev_flesh_rain.inc"
// The SAT consoles' drill and the red arms of what it judges: their own file, one concept.
#include "coop/config/config_registry_rows_dev_console.inc"
// The drill of a guest's walk into the gray cut-outs' box: its own file, one concept.
#include "coop/config/config_registry_rows_dev_gray_box.inc"
// The drill of a failed thread or mutex call under Wine: its own file, one concept.
#include "coop/config/config_registry_rows_dev_wine.inc"
// The toy voice drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_toy_voice.inc"
// The basalt pillars' drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hexpillar.inc"
// The teleport chamber drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_chamber.inc"
// The hole drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hole.inc"
// The laptop cameras' red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_laptop_camera.inc"
// The skin rig drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_skin_rig.inc"
// The ATM drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_atm.inc"
// The money count's red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_money_counts.inc"
// The awards drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_award.inc"
// The drill of a run the game ends by closing itself, and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_quit.inc"
// The Thunder Wisp's zap drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_wisp_zap.inc"
// The shrimp ritual's spawner drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_argy.inc"
// The photo album's red arms and drill knobs: their own file, one concept.
#include "coop/config/config_registry_rows_dev_photo_album.inc"
// The ride drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_ride.inc"
// The blade stick drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_velocity_stick.inc"
// The garbage gun drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_garbage_gun.inc"
// The held tool lane's drill and red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_hand_tool.inc"
// The drill of /lightning and the host's notice, and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_lightning.inc"
// The Arirals' shrimp eater's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_shrimp.inc"
// The world speed drill and its reds: their own file, one concept.
#include "coop/config/config_registry_rows_dev_world_speed.inc"
// The skull ritual drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_skullzone.inc"
// The lockers' drill and its red arm: their own file, one concept.
#include "coop/config/config_registry_rows_dev_lockers.inc"
// The Kerfus wheel's drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_kerfus_wheel.inc"
// The red arms of the level's own rolls: their own file, one concept.
#include "coop/config/config_registry_rows_dev_own_roll.inc"
// The virus signal screens' drill: its own file, one concept.
#include "coop/config/config_registry_rows_dev_virus.inc"
// The guest's acts drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_guest_acts.inc"
// The Furfur lanes' drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_furfur.inc"
// The egg pile drill and its red arms: their own file, one concept.
#include "coop/config/config_registry_rows_dev_egg_pile.inc"
