// coop/session/subsystems_teardown.cpp -- see coop/session/subsystems.h. The teardown half of the sync-module
// fan-out: DisconnectSlot for one peer that left, DisconnectAll for the session, split from subsystems.cpp under the modular
// file-size rule. A new lane's state is released here, in the order the calls stand.

#include "coop/session/subsystems.h"
#include "coop/session/world_event_subsystems.h"  // the world-event lanes' teardown
#include "coop/props/scoop.h"  // a shovel's or rake's dig at a trash pile or a grave is the host's
#include "coop/creatures/erie_carry.h"  // the living Erie a client carries
#include "coop/element/registry.h"  // ReportBandPeaksAtSessionEnd
#include "coop/net/session.h"
#include "ue_wrap/core/gc_pin.h"
#include "coop/element/death_seam.h"  // Drain and DropRecorded around a host's last-peer teardown
#include "ue_wrap/core/log.h"

#include "coop/props/trash_mirror.h"
#include "coop/props/module_hand.h"  // which desk modules a client moved last
#include "coop/session/desk_subsystems.h"
#include "coop/session/power_subsystems.h"
#include "coop/session/props_subsystems.h"
#include "coop/world/balance_sync.h"
#include "coop/interactables/comp_sync.h"
#include "coop/interactables/console_state_sync.h"
#include "coop/interactables/oven_progress_sync.h"  // the oven's screws and lid
#include "coop/interactables/meadow_db_sync.h"  // meadow signal-DB mirror (multiset shadow + join seed)
#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/notebook_sync.h"
#include "coop/world/email_sync.h"
#include "coop/interactables/laptop_power.h"  // the base computer's power level
#include "coop/interactables/laptop_power_intent.h"  // a client's press of its power button
#include "coop/interactables/laptop_parts_reset.h"   // a client's reset of the computer's loose parts
#include "coop/interactables/laptop_camera.h"  // the laptop's cameras
#include "coop/interactables/laptop_tab.h"  // the tab the PC's user is on
#include "coop/interactables/laptop_buffer_sync.h"  // the PC buffer quad lane
#include "coop/interactables/portable_pc_lid.h"  // the portable PC's lid lane
#include "coop/interactables/sleepingbag_sync.h"  // client fold/unfold verbs run on the host's source prop
#include "coop/interactables/floppy_slot_entry.h"
#include "coop/interactables/mirror_slot_entry.h"
#include "coop/interactables/floppy_slot_sync.h"
#include "coop/interactables/floppybox_sync.h"  // the disc crate LIFO lane
#include "coop/props/container_contents_sync.h"  // the world-container GObjStack slice
#include "coop/props/prop_record_refresh.h"  // a drive box or reel case republishes its record in place
#include "coop/interactables/signal_catch_sync.h"
#include "coop/interactables/signal_sync.h"
#include "coop/creatures/orb_authority.h"    // the black orb's encounter, judged by the host
#include "coop/world/ufo_sync.h"             // the ambient UFOs: the host's paths and the Midas run
#include "coop/player/puppet_identity.h"  // a puppet's touch never runs this machine's player's effects
#include "coop/player/sleep_rest.h"
#include "coop/player/nightmare_roll.h"
#include "coop/player/level_visit.h"
#include "coop/player/puppet_hide.h"
#include "coop/player/sleep_sync.h"
#include "coop/creatures/wisp_attack_sync.h"  // Killer Wisp coop: the host's pick, close and relay
#include "coop/world/sleep_events.h"
#include "coop/creatures/wisp_grab_hold.h"  // Killer Wisp: grab-window body placement (per-slot/full teardown)
#include "coop/creatures/wisp_tear_mirror.h"  // Killer Wisp coop: victim kill + tear mirror
#include "coop/items/player_inventory_sync.h"  // per-player inventory (host file scaffold)
#include "coop/player/stat_orders.h"  // an admin's orders to a player's stats: the kept session, the tokens answered Left
#include "coop/voice/toy_voice_client.h"
#include "coop/voice/toy_voice_host.h"
#include "coop/voice/voice_chat.h"
#include "coop/element/bind_wait.h"  // OnSlotLeft / Clear: the messages held for a deferred bind
#include "coop/props/host_spawn_watcher.h"  // the host's queued births
#include "coop/props/placed_end_wait.h"
#include "coop/props/prop_drop_intent.h"  // client-place -> host-auth keyed-prop DROP INTENT
#include "coop/props/self_end.h"  // a prop that ends by its own act ends on the host
#include "coop/cheats/cheat_request.h"  // the host's cheat tools, and a player's request for one
#include "coop/cheats/cheat_run.h"      // the creatures guests asked for
#include "coop/cheats/cheat_told.h"     // the open runs of told cheats
#include "coop/cheats/sandbox_gate.h"   // a client without the right does not use the Sandbox menu
#include "coop/player/hit_intent.h"  // a client's hit on a host entity as an intent the host judges
#include "coop/props/prop_damage_gate.h"  // a client never decides the damage of a prop it does not author
#include "coop/props/container_act_host.h"  // a client's take of a record out of a world container, judged and held on the host
#include "coop/props/container_act_request.h"  // a client's take of a record out of a world container, asked of the host first
#include "coop/props/prop_spawn_authoring.h"  // a PLAYER's spawn verb vs the world's own spawns
#include "coop/creatures/kerfur_convert.h"  // host-authoritative kerfur on/off conversion (the dupe fix)
#include "coop/creatures/kerfur_command.h"  // host-authoritative kerfur menu command relay, serving the requester
#include "coop/creatures/kerfur_command_seat.h"  // the one seat where an Omega's radial command is decided, on every route
#include "coop/requester_feedback/requester_feedback.h"  // what a verb the host runs for a client shows that client: the desk and the kerfur command both hold on it
#include "coop/creatures/kerfur_entity.h"  // the stable-KerfurId authority table
#include "coop/creatures/kerfur_form_assembler.h"  // script-body gate consumer (observe-only + containment counter)
#include "coop/world/vent_crawler_sync.h"
#include "coop/props/prop_can_state.h"
#include "coop/interactables/desk_short_sync.h"
#include "coop/world/world_sound_sync.h"
#include "coop/interactables/atv_passenger.h"
#include "coop/player/chair_seat.h"
#include "coop/interactables/atv_passenger_judge.h"
#include "coop/interactables/atv_riders.h"
#include "coop/interactables/garbage_bin_sync.h"
#include "coop/interactables/garbage_sync.h"
#include "coop/props/container_break.h"
#include "coop/props/hacksaw_cut.h"
#include "coop/props/prop_food_sync.h"
#include "coop/player/hand_record_sync.h"  // a held item's own record on its hand mirrors
#include "coop/items/item_contents.h"  // the host's count of the items a player owns
#include "coop/items/money_counts.h"   // and of the money items it holds
#include "coop/world/cover_sync.h"  // the desk's back plates and the stations' doors are the host's
#include "coop/world/plant_gate.h"  // the plant bodies a client refuses: its counts end with the session
#include "coop/props/mic_repeater_gate.h"  // the repeater toy's gate: its counts end with the session
#include "coop/world/bury/bury_sync.h"  // the bury lane's refused mints end with the session
#include "coop/interactables/woodchipper_gate.h"  // the chipper bodies a client refuses: its counts end with the session
#include "coop/world/plant_sync.h"
#include "coop/world/media_device_sync.h"
#include "coop/dev/dev_lanes.h"  // the developer drills, probes and selftests, wired in one place
#include "coop/save/save_transfer.h"
#include "coop/custom_picture/custom_picture.h"
#include "coop/object_content/content.h"  // the object-content lane
#include "coop/content_policy/content_lanes.h"  // what each kind of custom content does at an end
#include "coop/content_policy/host_list.h"  // the end of the list, owed to a joiner
#include "coop/content_policy/offer.h"   // what a host offers, and the window about it
#include "coop/content_policy/policy.h"  // what this client takes of a host's custom content
#include "coop/session/join_beacon.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/interactables/atv_part_intent.h"  // a client's work on an ATV's wheels and spare
#include "coop/interactables/atv_wash.h"  // a wash of an ATV another machine syncs
#include "coop/interactables/atv_sync.h"
#include "coop/interactables/drone_sync.h"
#include "coop/items/coingun_sync.h"
#include "coop/items/order_sync.h"
#include "coop/world/event_cue_sync.h"
#include "coop/world/easter_sync.h"
#include "coop/creatures/ambient_creature_sync.h"
#include "coop/world/ambient_births.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/world/explosion_sync.h"
#include "coop/world/explosion_parking.h"
#include "coop/world/event_fire_sync.h"
#include "coop/world/firefly_sync.h"
#include "coop/items/inventory_pickup_sync.h"
#include "coop/comms/chat_sync.h"
#include "coop/comms/ping.h"
#include "coop/commands/command_sync.h"
#include "coop/moderation/bring_limit.h"
#include "coop/moderation/cremate.h"  // the /cremate trips: listeners, the pump, a leaver, the session end
#include "coop/moderation/lightning.h"  // the /lightning runs
#include "coop/interactables/upgrade_sync.h"
#include "coop/interactables/turbine_sync.h"
#include "coop/world/flood_sync.h"   // the basement flood, the host's
#include "coop/world/soltomia_sync.h"   // the garage Soltomia on every machine
#include "coop/creatures/kerfur_dress_sync.h"   // an Omega's outfit and its pat
#include "coop/creatures/creature_show_copy.h"  // the states held for unbound mirrors
#include "coop/creatures/creature_show_host.h"  // the hooks and the marks of the shows
#include "coop/creatures/family_prop.h"  // the prop copies of creature families
#include "coop/creatures/furfur_toilet.h"
#include "coop/creatures/murderfur_hunt.h"  // whom the host's murder kerfur hunts
#include "coop/creatures/follower_host.h"  // the following Ariral's shove mark
#include "coop/creatures/creature_carry.h"  // what a host's creature carries
#include "coop/creatures/creature_shove.h"  // the props a creature's shove moved
#include "coop/creatures/let_go_request.h"  // the guests asked to let go
#include "coop/creatures/gun_thief_host.h"  // the gun-stealing Ariral's states
#include "coop/world/sound_relay.h"   // a player's own sounds at a place
#include "coop/interactables/generator_sync.h"   // a portable generator's fuel and on/off, the host's
#include "coop/interactables/atv_spawn_ask.h"  // a client's spawn-menu ATV: the asks end with the session
#include "coop/props/printer_sync.h"            // a 3D print and its printed object
#include "coop/interactables/woodchipper_sync.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/interactables/keypad_sync.h"
#include "coop/world/sky_sync.h"
#include "coop/world/time_sync.h"
#include "coop/interactables/window_draw_stream.h"
#include "coop/interactables/surface_wash.h"  // how clean a sink, a toilet and a shower are
#include "coop/interactables/window_sync.h"
#include "coop/session/rig_verdict.h"  // Rearm: after DisconnectAll the connection says its own verdicts
#include "coop/props/pile_look.h"
#include "coop/player/puppet_carry_drive.h"
#include "coop/props/copy_lock.h"  // the held copies, let go at session end
#include "coop/props/prop_park.h"  // the parks' held Characters, given back at session end
#include "coop/props/rider_hold.h"  // the holds on welded Characters' movement, released last
#include "coop/props/trash_native_hold.h"  // the load catch on the join's save spawns
#include "coop/items/broom_stroke.h"
#include "coop/interactables/verb_lanes.h"  // the interactable lanes on a device's own verbs, at the script gate
#include "coop/creatures/kerfus_lanes.h"  // the plain kerfur: its brain on the host, its state and drive, its verbs
#include "coop/creatures/served_player.h"  // an actor the host runs for a client reads that client as its player
#include "coop/creatures/slapper_target.h"  // a slapper hunts the player whose deed brought it
#include "coop/world/storm_target.h"       // one lightning roll, one player
#include "coop/world/spooker_sync.h"       // the prop that flies at a player is one for all
#include "coop/items/broom_push.h"
#include "coop/save/save_notice.h"
#include "coop/player/item_activate.h"
#include "coop/player/cremator_hit.h"
#include "coop/player/skin_preview.h"
#include "coop/player/local_body.h"  // the once-a-session skin line, said again in the next session
#include "coop/building/building_adopt.h"  // a joiner's copies of the host's pieces
#include "coop/building/building_join.h"  // and the pieces the host lost since its save was cut
#include "coop/building/building_lifecycle.h"  // the building lane's session end
#include "coop/creatures/npc_adoption.h"
#include "coop/creatures/kerfur_prop_adoption.h"
#include "coop/creatures/npc_ride.h"  // the ATV rides it holds end with the session
#include "coop/creatures/npc_sync.h"
#include "coop/world/world_actor_sync.h"  // non-Character event-actor transform mirror (sibling of npc_sync)
#include "coop/creatures/piramid_sync.h"  // piramid event choreography lane (mirror brain refused at the gate + PyramidGather)
#include "coop/creatures/geom_octa_sync.h"  // the Geom Octa's lane: its host decisions and each peer's look, observed
#include "coop/props/prop_lifecycle.h"
#include "coop/props/pile_spawn_bind.h"       // OnDisconnect: a client's own parked clumps go back to the game
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"
#include "coop/props/join_membership_sweep.h"  // the join claim and sweep
#include "coop/world/alarm_sync.h"  // base radar alarm shared-world toggle
#include "coop/interactables/serverbox_sync.h"  // host-authoritative signal-server sim state
#include "coop/interactables/server_upgrade_sync.h"  // the servers' physical upgrades
#include "coop/interactables/world_repair.h"  // the whole-world repair buttons are the host's
#include "coop/interactables/door_dent_sync.h"
#include "coop/creatures/roach_sync.h"  // host-authoritative roach-infestation mirror
#include "coop/creatures/owner_entity_sync.h"
#include "coop/creatures/npc_mirror_brain.h"  // a parked family's mirror runs none of its Blueprint graph
#include "coop/creatures/wisp_field.h"  // the blue wisp's field takes a machine's own player alone
#include "coop/creatures/wisp_touch.h"  // a coloured wisp's touch of a guest
#include "coop/creatures/walker_lanes.h"  // the walking mannequin: its brain refused on a client, its claim, state and gaze
#include "coop/items/hook_sync.h"  // the hook lane: owner-phase stream, mirrors, the tick park
#include "coop/world/event_active_sync.h"  // the native activeEvents registry probe
#include "coop/world/creature_event_relay.h"  // the host's creature events, carried to every client's count
#include "coop/world/ground_hose_sync.h"
#include "coop/world/light_string_sync.h"
#include "coop/world/spill_sync.h"
#include "coop/world/weather_sync.h"
#include "coop/world/fridge_knock_sync.h"  // the basement fridge's knocks are the host's
#include "coop/world/flesh_rain_sync.h"    // the host's flesh rain on every player
#include "coop/world/skele_chair_sync.h"   // the skeleton in the centre chair for every player
#include "coop/world/story_trigger_sync.h"
#include "coop/world/skullzone_sync.h"     // the skull ritual
#include "coop/interactables/woodchipper_chip_sync.h"
#include "coop/photo/album_host.h"  // the photo album: the host's judge and what it owes a joiner
#include "coop/photo/album_sync.h"  // the laptop's photo album, one for every player
#include "coop/photo/photo_flash_sync.h"
#include "coop/props/craft_sync.h"  // a workbench's crafting is the host's
#include "coop/props/detector_sync.h"  // a metal detector's beep and pulse, every player's
#include "coop/interactables/cremator_fuel.h"  // the cremator's fuel, valve and nozzle are the host's
#include "coop/props/bucket_level_judge.h"  // a client's carried bucket's water level, the host's to judge
#include "coop/props/bucket_pour.h"  // a client's tipped bucket pours on the host
#include "coop/interactables/deck_play_sync.h"
#include "coop/interactables/desk_input_sync.h"
#include "coop/interactables/desk_ping_sync.h"
#include "coop/interactables/drive_payload_sync.h"  // a drive's row, the host's
#include "coop/interactables/desk_snd_fx.h"
#include "coop/interactables/dish_calib_sync.h"
#include "coop/interactables/dish_hashcode_sync.h"
#include "coop/interactables/sat_console_sync.h"  // the SAT console's shared commands run on the host
#include "coop/world/daily_task_sync.h"
#include "coop/player/puppet_seat.h"
#include "coop/creatures/kerfur_command_wire.h"  // a kerfur command's chunks, dropped with the peer that sent them
#include "coop/creatures/kerfur_command_answer.h"  // a consumed-held answer owed to a peer that left
#include "coop/props/fireext_sync.h"  // a fire extinguisher's foam shown on every peer, and a client's damage asked of the host
#include "coop/content_fetch/content_fetch.h"  // a file asked for by its hash
#include "coop/interactables/grime_decal_drain.h"
#include "coop/world/bury/bury_host.h"  // the host's mounds: a leaver's rows
#include "coop/props/trash_channel.h"
#include "coop/props/prop_syncer_host.h"   // HOST: judge a syncing client's rows

namespace coop::subsystems {

void DisconnectSlot(coop::net::Session& session, int slot) {
    // The props lanes' part: the snapshot drain to this slot, its half assemblies and seed brackets,
    // and what it had in flight (props_subsystems.h names the calls that stay below).
    coop::subsystems::props::OnPeerLeft(slot);
    // Drop any in-flight save stream and close the world-ready send gate for the departed slot; a
    // rejoin re-opens both fresh.
    coop::save_transfer::CancelForSlot(slot);
    // Nothing to beacon to a peer that left; a recycled slot must start silent rather than
    // inherit the departed joiner's phase.
    coop::join_beacon::CancelForSlot(slot);
    session.MarkSlotWorldReady(slot, false);
    // A slot teardown is a roster row transition: the leaver's half assemblies and seed brackets
    // must not survive into a recycled occupant.
    coop::floppy_slot_sync::OnPeerGone(static_cast<uint8_t>(slot));
    coop::dish_hashcode_sync::OnPeerGone(static_cast<uint8_t>(slot));
    coop::atv_spawn_ask::OnPeerGone(static_cast<uint8_t>(slot));  // its pace and its first-refusal word
    coop::sat_console_sync::OnPeerGone(static_cast<uint8_t>(slot));  // its chunks, owed blobs and pace; the consoles it used run on
    coop::creature_show_host::OnPeerLeft(slot);  // the states marked to go to it alone
    coop::let_go_request::OnPeerLeft(slot);  // the request made of it, and the hold it let pass
    coop::daily_task_sync::OnPeerGone(static_cast<uint8_t>(slot));  // a departed slot is owed no task
    coop::kerfur_command_wire::OnPeerGone(static_cast<uint8_t>(slot));  // a kerfur command it had half sent
    coop::building_join::ClearJoinPieces(slot);  // the piece keys kept at its save cut
    coop::garbage_bin_sync::OnPeerGone(static_cast<uint8_t>(slot));  // a replay it was still owed
    coop::media_device_sync::OnPeerLeft(slot);  // and a refused edit's answer
    coop::laptop_camera::OnPeerLeft(slot);  // what it was still owed about the cameras
    coop::kerfur_command_answer::OnPeerGone(static_cast<uint8_t>(slot));  // a consumed-held answer it was owed
    coop::signal_sync::OnDisconnectSlot(slot);
    coop::email_sync::OnDisconnectSlot(slot);
    // Shut the chat lane's per-slot seed gate: the next occupant has none of the history, so it
    // must get its seed before it hears a live line.
    coop::chat_sync::OnSlotDisconnected(slot);
    coop::command_sync::OnSlotDisconnected(slot);  // the leaver's command rate bucket and notice clocks
    coop::moderation::cremate::OnDisconnectSlot(slot);  // the leaver's trip to the crematorium ends
    coop::stat_orders::OnSlotDisconnected(static_cast<uint8_t>(slot));  // every order and query still waiting on the leaver is answered Left
    // Per-slot cleanup: only subsystems with per-slot state are called here; the global-state ones
    // are handled by DisconnectAll.
    coop::trash_mirror::OnDisconnectForSlot(slot);  // phase 1: retire the leaver's trash mirrors BEFORE the generic mirror drain (else the rooted actor leaks)
    coop::trash_channel::OnGrabHolderLeft(session, static_cast<uint8_t>(slot));  // the leaver's carried clump is let go: it falls, streams, lands
    coop::erie_carry::OnPeerLeft(static_cast<uint8_t>(slot));  // and its carried Erie
    coop::broom_stroke::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's stroke rate goes with it
    coop::ping::OnPeerLeft(slot);                                  // and its mark
    coop::hand_record_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's hand record goes
    coop::item_contents::OnPeerLeft(static_cast<uint8_t>(slot));  // its held pour is dropped; its counts stay for a rejoin
    coop::money_counts::OnPeerLeft(static_cast<uint8_t>(slot));  // its reserved money unit is given back; its count stays
    coop::fireext_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's spray ends and its intent tallies are printed
    coop::kerfus_lanes::OnPeerLeft(static_cast<uint8_t>(slot));  // and the Kerfuses it turned on follow the host again (its verbs' queue goes with its slot)
    coop::dish_calib_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // and its precision-intent budget
    coop::drive_payload_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // and its drive rows in assembly, its brought drives
    coop::wisp_grab_hold::OnPeerLeft(static_cast<uint8_t>(slot));  // drop the leaver's grab-window puppet hold
    coop::wisp_attack_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // and the wisps' hold and protection of its slot
    coop::remote_prop::OnDisconnectForSlot(slot);
    coop::prop_syncer_host::OnSlotLeft(static_cast<uint8_t>(slot));  // the rows the leaver synced end, with no word to it
    coop::self_end::OnSlotLeft(static_cast<uint8_t>(slot));  // and it sees no impostor it was asked about
    coop::element::bind_wait::OnSlotLeft(slot);  // and the messages it sent that wait for a prop to bind
    coop::item_activate::OnDisconnectForSlot(slot);
    coop::device_occupancy::OnDisconnectForSlot(slot);  // release a leaver's device claims
    coop::object_content::OnPeerLeft(slot);  // its send set and its snapshot
    coop::content_fetch::OnPeerLeft(slot);  // its asks for files
    coop::content_policy::host_list::OnPeerLeft(slot);  // and the word it was owed
    coop::window_draw_stream::OnPeerLeft(slot);  // and its queued window dabs and dab budget
    coop::desk_input_sync::OnPeerLeft(slot);  // clear a leaver's dangling coordIsPing (its ping would swallow every peer's desk keys)
    coop::desk_ping_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // and its unrun verdict and the scan it pinged
    coop::signal_catch_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // and the catch marked as its
    coop::desk_snd_fx::OnPeerLeft(slot);  // host-owned teardown of the leaver's loop sounds (broadcast OFF)
    coop::deck_play_sync::OnPeerLeft(slot);
    coop::comp_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // and the refiner's decode it began is the host's
    coop::flesh_rain_sync::OnPeerLeft(slot);  // the rain begun for the leaver ends at once: before the next line lets it read the host
    coop::slapper_target::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's slappers walk off, before they can read the host
    coop::served_player::OnPeerLeft(static_cast<uint8_t>(slot));  // robots serving the leaver read the host
    coop::murderfur_hunt::OnPeerLeft(static_cast<uint8_t>(slot));  // a murder kerfur that hunted the leaver chooses again
    coop::furfur_toilet::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's Furfurs end or go to the host
    coop::walker_lanes::OnPeerLeft(static_cast<uint8_t>(slot));  // a walker that hunted the leaver chooses again, and the level the leaver sent is dropped
    coop::subsystems::power::OnPeerLeft(static_cast<uint8_t>(slot));  // and its panel presses, generator ops and tower ops
    coop::spill_sync::OnPeerLeft(slot);  // and its spill, mark and wipe budgets
    coop::grime_decal_drain::OnPeerLeft(slot);  // and the decal binds it held
    coop::bury_host::OnPeerLeft(slot);  // and the mound rows it was sent
    coop::voice_chat::OnDisconnectSlot(slot);  // drop the leaver's voice channel + icon state
    coop::puppet_hide::Forget(static_cast<uint8_t>(slot));  // the reasons its copy was hidden for end with it
    coop::chair_seat::OnPeerLeft(static_cast<uint8_t>(slot));  // the chair the leaver sat on is free
    coop::puppet_seat::Forget(static_cast<uint8_t>(slot));  // and the seat its body was held on
    coop::level_visit::OnPeerLeft(static_cast<uint8_t>(slot));  // and what its poses said of a visited map
    coop::sleep_sync::OnDisconnectForSlot(slot);  // the leaver's rest state back to awake, told to every client
    coop::owner_entity_sync::OnPeerLeftSlot(slot);  // destroy the leaver's owner-entity mirrors (its eyer dies with it)
    coop::ground_hose_sync::OnPeerLeftSlot(slot);  // the leaver's half-sent hoses
    coop::light_string_sync::OnPeerLeftSlot(slot);  // what the leaver still asked or was owed
    coop::hook_sync::OnPeerLeftSlot(slot);  // the leaver's OWNER-PHASE hook mirrors; anchored ones are the host's and stay
    coop::player_inventory_sync::OnDisconnectForSlot(slot);  // re-arm the on-join push; the leaver's profile stays held
    coop::detector_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // its detector's check budget and what was last heard of it
}

DisconnectStats DisconnectAll(DisconnectEdge edge) {
    // A host that lives on keeps the death seam's hold (below), so the ends already recorded are handed to their handlers
    // now, while each lane's state is whole: a lane resets after it has seen every death of its session. The session end
    // drops them with its release, as before.
    if (edge == DisconnectEdge::LastPeerLeft) coop::element::death_seam::Drain();
    // First: the teardown's reveals (mirror_defer::Reset, below) then find no row to apply.
    coop::npc_ride::OnDisconnect();
    coop::wisp_touch::OnDisconnect();  // the pending touches and the scene here, before any mirror goes
    // The trash mirrors first, before ForceRelease, which can consume a carried one without
    // releasing its GC pin -- and a rooted pending-kill actor anchors its world's whole Outer
    // chain. Retiring them here un-roots, destroys and evicts each drive, so ForceRelease sees no
    // live mirror and no stale drive entry.
    coop::trash_mirror::OnDisconnect();
    coop::pile_look::OnDisconnect();
    coop::pile_spawn_bind::OnDisconnect();   // this client's own parked clumps go back to the game, before ForceRelease
    coop::trash_native_hold::ReleaseUnbound();   // and the load hold's unbound ones, the same way
    coop::remote_prop::ForceRelease();
    // A disconnect mid-snapshot drops the armed claim set (dangling actor pointers must not survive
    // into the next session); no sweep.
    coop::join_membership_sweep::ResetClaimTracking();
    DisconnectStats stats;
    stats.initProcessedDropped = coop::prop_lifecycle::OnDisconnect().initProcessedDropped;
    stats.snapPending = coop::prop_snapshot::OnDisconnect();
    coop::join_beacon::OnDisconnect();
    coop::npc_sync::OnDisconnect();
    coop::easter_sync::OnMirrorsEnding();  // before the drain: a bunny's copy destroyed with eggs out bears an angry one
    coop::world_actor_sync::OnDisconnect(edge);  // drain WorldActor mirrors (K2 client ones) + clear host reverse-map; on LastPeerLeft the host keeps both
    coop::piramid_sync::OnDisconnect();  // the held gather's eid and the gather counts (the watches stay for the process)
    coop::geom_octa_sync::OnDisconnect();  // the host's verdict counts and the counters (the watches stay latched)
    coop::npc_adoption::OnSessionEnd();  // drop pending deferred adoptions + reset latches
    coop::building_adopt::Reset();  // the pieces still being looked up
    coop::building_join::OnSessionEnd();  // the piece keys kept at each joiner's save cut
    coop::building_lifecycle::OnSessionEnd();  // the piece rows, never the actors
    coop::kerfur_prop_adoption::OnSessionEnd();  // drop pending prop-form kerfur adoptions
    coop::dev::dev_lanes::EndSession();  // [dev] the probes' verdicts, before the prop seams reset below, then each drill back to its first step
    coop::rig_verdict::Rearm();  // a drill that restarts after this says its own verdict, after the probes said theirs
    coop::props::placed_end_wait::Reset();  // no answer comes from an ended session
    coop::prop_drop_intent::Reset();  // clear the client park set + pending places
    coop::self_end::OnDisconnect();  // the waiting contacts and the open impostor questions
    coop::prop_spawn_authoring::Reset();  // drop the menu bracket + the resolved spawn verbs
    coop::host_spawn_watcher::OnDisconnect();  // drop the queued births and the session pointer
    coop::kerfur_convert::OnDisconnect();  // clear the open conversion verbs
    coop::kerfur_form_assembler::OnDisconnect();  // dump the containment SUMMARY (always)
    // The session's hold on the script gate ends with the session's state here -- the one release path,
    // reached from net_pump::TearDownSession -- so the lanes below tear down as they always have. A session
    // that lives on (a host whose last client left) keeps it: the host's own watches (an event that begins,
    // a fire it runs) go on seeing, and the key index it feeds stays seeded; a release there left a gap of
    // a tick in which an event the host made went unseen.
    if (edge == DisconnectEdge::SessionEnd) ReleaseSessionGateHold();
    if (edge == DisconnectEdge::SessionEnd) coop::cheats::cheat_told::DropOpenRuns();  // else the leaver's run is told
    if (edge == DisconnectEdge::SessionEnd) coop::cheats::ForgetGuestShared();  // they stay; only the count starts over
    coop::kerfur_entity::OnDisconnect();  // clear the KerfurId table + free its reserved host ids
    coop::kerfur_command::OnDisconnect();  // drop pending menu commands
    coop::kerfur_command_seat::OnDisconnect();  // drop the cached session (the watch stays registered)
    coop::kerfur_dress_sync::OnDisconnect();  // the words held for unbound Omegas, the pat budgets
    coop::requester_feedback::OnDisconnect();  // say the routed counts, close the scope
    coop::subsystems::props::OnDisconnect(edge);  // the props lanes' state, tallies and latches (from the remover queues to the driven props)
    coop::module_hand::Clear();  // both edges: with no client left, no module is a client's
    coop::cheats::OnDisconnect();  // forget the last cheat's status
    coop::cheats::sandbox_gate::OnDisconnect();  // a client's menu watches are retired
    coop::hit_intent::OnDisconnect();  // forget the once-per-session log latches
    coop::cremator_hit::OnDisconnect();  // say the cremator hits sent and applied, forget the once-per-session latches
    coop::vent_crawler_sync::OnDisconnect();
    coop::hand_record_sync::OnDisconnect();  // the hands' records and half-assemblies
    coop::item_contents::OnDisconnect();  // the held pours are dropped; the counts stay with the world
    coop::money_counts::OnDisconnect();  // the reserved money units are given back; the counts stay with the world
    coop::cover_sync::OnDisconnect();  // the covers sent, the asks and states queued
    coop::sound_relay::OnDisconnect();
    coop::desk_short_sync::OnDisconnect();
    coop::plant_gate::OnDisconnect();  // say the refused counts, start the next session from zero
    coop::mic_repeater_gate::OnDisconnect();  // say the repeater toy's counts, start the next session from zero
    coop::bury_sync::OnDisconnect();  // a client's refused mound mints: said, and started again from zero
    coop::woodchipper_gate::OnDisconnect();  // say the refused ticks and the asks, start the next session from zero
    coop::plant_sync::OnDisconnect();
    coop::media_device_sync::OnDisconnect();
    coop::world_sound_sync::OnDisconnect();
    coop::garbage_sync::OnDisconnect();  // say the cancelled container ticks
    coop::garbage_bin_sync::OnDisconnect();
    coop::sleepingbag_sync::OnDisconnect();
    coop::item_activate::OnDisconnect();
    coop::weather_sync::OnDisconnect();
    coop::explosion_sync::OnDisconnect();  // the class table, the counters, the request lane's queues, the shots lane's tables
    coop::explosion_parking::OnDisconnect();  // the counters, after a summary
    coop::interactable_sync::OnDisconnect();
    coop::keypad_sync::OnDisconnect();
    coop::time_sync::OnDisconnect();
    coop::sky_sync::OnDisconnect();
    coop::subsystems::power::OnDisconnect();
    coop::atv_part_intent::OnDisconnect();  // the session's part counters, the senders' budgets
    coop::atv_wash::OnDisconnect();  // the falls not yet sent, the senders' budgets
    coop::atv_sync::OnDisconnect(edge);  // on LastPeerLeft the host keeps its index and seat rows
    coop::atv_riders::OnDisconnect(edge);  // after the lane's end, so the seat table's exits reached the riders' subscribers
    coop::atv_passenger_judge::OnDisconnect();  // the riders seen dead or fallen
    coop::atv_passenger::OnDisconnect(edge);  // a session end stands a seated rider up; on LastPeerLeft the host keeps its seat
    coop::chair_seat::OnDisconnect(edge);  // who sat where; on LastPeerLeft the host keeps its own seat
    coop::drone_sync::OnDisconnect();
    coop::order_sync::OnDisconnect();
    coop::coingun_sync::OnDisconnect();  // dump the lane summary + drop the sold-set, the awaited asks and the cached gun
    coop::firefly_sync::OnDisconnect();
    coop::subsystems::world_events::OnDisconnect(edge);  // the event cues, the ambient creatures and fixtures, the scheduled and active events, the creature relay
    coop::owner_entity_sync::OnDisconnect(edge);  // destroy ALL owner-entity mirrors (our spawned actors must not linger into SP), ahead of the marks they end under
    coop::npc_mirror_brain::OnDisconnect();  // what the graph watches refused, and every mark
    coop::creature_show_copy::OnDisconnect();  // the states held for unbound mirrors, the host's words about them
    coop::creature_show_host::OnDisconnect();  // the last guest left or the session ended: hooks and marks off
    coop::family_prop::OnDisconnect();  // the prop copies forgotten
    coop::wisp_field::OnDisconnect();  // the gravity a blue wisp's copy still holds goes back
    coop::follower_host::OnDisconnect();  // the shove run's mark
    coop::let_go_request::OnDisconnect();  // the open requests end, the holds let pass are forgotten
    coop::gun_thief_host::OnDisconnect(edge);  // after the line above, so an ended request finds its thief's state
    coop::creature_shove::OnDisconnect();  // the noted props
    coop::creature_carry::OnDisconnect(edge);  // the carried records go with the session alone
    coop::walker_lanes::OnDisconnect();  // the walker lanes' records, queue and hooks
    coop::alarm_sync::OnDisconnect();  // drop the cached trigger and any owed change
    coop::serverbox_sync::OnDisconnect();  // the poll baseline and the session
    coop::server_upgrade_sync::OnDisconnect();  // verb snapshots + parked canonical + deny records
    coop::world_repair::OnDisconnect();  // the refusals counted and the session
    coop::floppy_slot_sync::OnDisconnect();  // drop the slot shadows, the retry set and the per-sender rate windows
    coop::floppy_slot_entry::OnDisconnect();  // counters, then the transit marks and the interceptors: the line above drops the UFunctions they name
    coop::mirror_slot_entry::OnDisconnect();
    coop::orb_authority::OnDisconnect(edge);  // the encounters the host was judging; on LastPeerLeft it keeps them
    coop::ufo_sync::OnDisconnect();  // the paths sent and pending
    coop::puppet_identity::OnDisconnect();  // the resolved classes and stubs, the grunt window
    coop::scoop::OnDisconnect();
    coop::roach_sync::OnDisconnect();  // drop snapshot assembly + tracked set + baselines
    coop::hook_sync::OnDisconnect();  // same, for every hook mirror, anchored included
    coop::skin_preview::OnDisconnect();  // despawn the skin-picture mannequin
    if (edge == DisconnectEdge::SessionEnd) coop::local_body::OnSessionEnd();  // the once-a-session skin line
    coop::inventory_pickup_sync::OnDisconnect();
    coop::chat_sync::OnDisconnect();
    coop::ping::OnDisconnect();  // every mark ends with the session, or with the last client
    coop::command_sync::OnDisconnect();  // every command rate bucket and notice clock
    coop::moderation::cremate::OnDisconnect();  // every trip to the crematorium, with no line
    coop::moderation::lightning::OnDisconnect();  // every /lightning run, its rest dropped
    coop::moderation::bring_limit::OnDisconnect();  // who was brought when
    coop::stat_orders::OnDisconnect();  // every order and query still waiting is answered Left, the kept session stays
    coop::turbine_sync::OnDisconnect();
    coop::woodchipper_sync::OnDisconnect();
    coop::atv_host_sync::OnDisconnect();
    coop::flood_sync::OnDisconnect();
    coop::generator_sync::OnDisconnect();
    coop::atv_spawn_ask::OnDisconnect();  // the asks' pace and tally
    coop::soltomia_sync::OnDisconnect();
    coop::printer_sync::OnDisconnect(edge);  // on LastPeerLeft the host keeps its printed objects and its jobs
    coop::upgrade_sync::OnDisconnect();  // and its own upgrade panel buys locally again
    coop::device_occupancy::OnDisconnect(edge);
    coop::notebook_sync::OnDisconnect();  // and its last-published text
    coop::console_state_sync::OnDisconnect();
    coop::signal_catch_sync::OnDisconnect();
    coop::laptop_power::OnDisconnect(edge);  // the last level said and held; the chain tracker stays
    coop::laptop_power_intent::OnDisconnect(edge);
    coop::laptop_parts_reset::OnDisconnect(edge);
    coop::laptop_tab::OnDisconnect();
    coop::laptop_camera::OnDisconnect(edge);  // on LastPeerLeft the host keeps which camera is lit
    coop::portable_pc_lid::OnDisconnect();
    coop::laptop_buffer_sync::OnDisconnect();  // quad shadow + assembler
    coop::floppybox_sync::OnDisconnect();  // box shadows + taken-ring + canonical retries
    coop::dev::dev_lanes::RearmSelftests();  // [dev] the selftests re-arm for the next session
    coop::subsystems::desk::OnDisconnect(edge);  // the desk, the drives and the dishes: each lane's counters, shadows and sessions
    coop::oven_progress_sync::OnDisconnect();  // the known ovens + parked masks
    coop::sleep_sync::OnDisconnect();
    coop::nightmare_roll::OnDisconnect();
    coop::level_visit::OnDisconnect(edge);
    coop::sleep_events::OnDisconnect();
    coop::puppet_hide::OnDisconnect();  // every copy hidden for a dream or a visit is shown
    coop::sleep_rest::OnDisconnect(edge);  // the session ended: a rest goes back; a host's last client left: its sleep is declared again
    coop::wisp_attack_sync::OnDisconnect(edge);  // the picks and the holds; on LastPeerLeft the open grab windows stay
    coop::wisp_tear_mirror::OnDisconnect();  // clear any armed victim-death deadline
    coop::wisp_grab_hold::OnDisconnect();  // release a live self-grab (un-strand MOVE_None) and drop the holds
    coop::player_inventory_sync::OnDisconnect();  // client: clear the send-dedup and any pending apply; host: nothing
    coop::email_sync::OnDisconnect(edge);  // the two libraries' lanes likewise keep their pens at LastPeerLeft
    coop::signal_sync::OnDisconnect(edge);
    coop::meadow_db_sync::OnDisconnect(edge);  // shadow, pending, seed snapshots; LastPeerLeft keeps the host's pen
    coop::comp_sync::OnDisconnect();
    coop::voice_chat::OnDisconnect();
    // The toys' voices go with the session, not with its last guest: the host's own recordings stay.
    if (edge == DisconnectEdge::SessionEnd) coop::voice::toy::host::OnSessionEnd();
    if (edge == DisconnectEdge::SessionEnd) coop::voice::toy::client::OnSessionEnd();  // and every recording kept here
    coop::window_sync::OnDisconnect();
    coop::surface_wash::OnDisconnect();  // the changes not yet sent
    coop::window_draw_stream::OnDisconnect();
    coop::broom_stroke::OnDisconnect();  // with no session the game's broom sweeps as written
    coop::verb_lanes::OnDisconnect(edge);  // and each verb lane's counters and summary line (a sender's queue goes with its slot)
    coop::kerfus_lanes::OnDisconnect();  // and the Kerfus lanes' records and waiting states
    coop::slapper_target::OnDisconnect(edge);  // the slappers' records; on LastPeerLeft the host's stay
    coop::served_player::OnDisconnect();  // and every served robot's record: its seams disarm
    coop::murderfur_hunt::OnDisconnect();  // the murder kerfurs' hunts forgotten
    coop::storm_target::OnDisconnect();
    coop::spooker_sync::OnDisconnect();  // the running roll ends: the impulse hook disarms, the spooker gets its vel back
    coop::broom_push::OnDisconnect();  // forget pushes not yet handed on
    coop::erie_carry::OnDisconnect();  // a carried Erie falls out of its puppet's hand
    coop::puppet_carry_drive::OnDisconnect();  // drop all puppet-held clump drives
    coop::element::bind_wait::Clear("disconnect");  // the messages waiting for a bind go with the session
    coop::copy_lock::OnDisconnect();
    coop::prop_park::OnDisconnect();  // after both receivers gave their props back: the holds a park still has
    coop::rider_hold::OnDisconnect();  // last: any movement still held ticks again
    coop::balance_sync::OnDisconnect();  // drop what the balance lane owes
    coop::spill_sync::OnDisconnect(edge);
    coop::ground_hose_sync::OnDisconnect();
    coop::light_string_sync::OnDisconnect(edge);  // who hung each string stays while the host's session lives
    // Last, after every element drain: the client's transfer state, its received identity map (whose binds resolve
    // against Elements, so it must outlive their drain) and the ephemeral zcoop_<pid> slot the join wrote, which the
    // boot sweep's one-hour cutoff would otherwise collect. On a host this clears its own per-slot streams only.
    coop::save_transfer::OnDisconnect();
    coop::object_content::OnDisconnect(edge);  // the picture lane's tables
    // The pictures held and the host's table go as at a new world. A host whose last client left keeps both: his world stands,
    // and a drop would read and encode every picture in it again.
    if (edge == DisconnectEdge::SessionEnd) coop::custom_picture::OnWorldChange();
    // The content kinds' files likewise: a host keeps what it made and offers for the guest who comes next, and drops what
    // was still on its way to the one who left. A session's end drops the rows and the files a guest received.
    if (edge == DisconnectEdge::SessionEnd) coop::content_policy::content_lanes::SessionEnd();
    else coop::content_policy::content_lanes::LastPeerLeft();
    coop::content_policy::OnDisconnect();  // the host's key and this session's answers go; the gates are shut until the next connect
    coop::content_policy::offer::OnDisconnect();  // what the host offered, and the window about it
    coop::content_policy::host_list::OnDisconnect();  // the joiners owed the end of the list
    coop::save_notice::OnDisconnect();  // drop the save count and the once-said latch
    coop::fridge_knock_sync::OnDisconnect();
    coop::flesh_rain_sync::OnDisconnect();
    coop::skele_chair_sync::OnDisconnect();
    coop::story_trigger_sync::OnDisconnect();
    coop::skullzone_sync::OnDisconnect();
    coop::woodchipper_chip_sync::OnDisconnect();
    coop::photo_flash_sync::OnDisconnect();
    // The photo album is read anew after a session. A host whose last guest left keeps what it knows: a picture that
    // waits is still written, and the ledgers went with their peers.
    if (edge == DisconnectEdge::SessionEnd) coop::album_sync::OnDisconnect();
    if (edge == DisconnectEdge::SessionEnd) coop::album_host::OnDisconnect();
    coop::door_dent_sync::OnDisconnect();
    coop::craft_sync::OnDisconnect();
    coop::detector_sync::OnDisconnect();
    coop::cremator_fuel::OnDisconnect();  // the values sent and known
    coop::bucket_pour::OnDisconnect();  // the blobs held, the budgets
    coop::bucket_level_judge::OnDisconnect();  // the level judge's counts and budgets
    coop::element::Registry::Get().ReportBandPeaksAtSessionEnd();  // the drains above freed their ids: say each id band's peak
    // Every pin on a world-scoped object is session-scoped, so after a full teardown the
    // world-scoped pin count must be zero. A non-zero answer names the module still anchoring the
    // departing world's Outer chain, the condition that makes the next map load in this process
    // adopt an uncollected corpse and die on its null WorldSettings.
    ue_wrap::GcPin::ReportWorldScopedPins("DisconnectAll");
    // The teardown's own destroys were recorded by the kept seam, for lanes that have just reset: dropped, as the session
    // end's release drops them, so no handler meets a stale element id after its lane's reset.
    if (edge == DisconnectEdge::LastPeerLeft) {
        const size_t dropped = coop::element::death_seam::DropRecorded();
        if (dropped > 0) UE_LOGI("death_seam: %zu end(s) the teardown's own destroys recorded dropped", dropped);
    }
    return stats;
}

}  // namespace coop::subsystems
