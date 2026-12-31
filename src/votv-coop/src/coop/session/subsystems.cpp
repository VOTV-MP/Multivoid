// coop/session/subsystems.cpp -- see coop/session/subsystems.h. The sync-module fan-out lists;
// a new sync feature wires in here.

#include "coop/props/trash_mirror.h"
#include "coop/session/subsystems.h"
#include "coop/session/desk_subsystems.h"
#include "coop/session/devices_subsystems.h"
#include "coop/session/power_subsystems.h"
#include "coop/session/props_subsystems.h"
#include "coop/session/world_event_subsystems.h"

#include "coop/element/object_scan_hub.h"  // the shared pass over the object index
#include "coop/world/balance_sync.h"
#include "coop/interactables/comp_sync.h"
#include "coop/interactables/console_state_sync.h"
#include "coop/interactables/deck_play_sync.h"
#include "coop/interactables/desk_input_sync.h"
#include "coop/interactables/desk_ping_sync.h"
#include "coop/interactables/oven_progress_sync.h"  // the oven's screws and lid
#include "coop/items/order_queue_sync.h"  // the delivery order queue, the host's, mirrored
#include "coop/interactables/drive_payload_sync.h"  // a drive's row, the host's
#include "coop/interactables/meadow_db_sync.h"  // meadow signal-DB mirror (multiset shadow + join seed)
#include "coop/interactables/desk_snd_fx.h"
#include "coop/interactables/dish_calib_sync.h"
#include "coop/interactables/dish_hashcode_sync.h"
#include "coop/interactables/sat_console_sync.h"  // the SAT console's shared commands run on the host
#include "coop/world/daily_task_sync.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/notebook_sync.h"
#include "coop/world/email_sync.h"
#include "coop/interactables/laptop_camera.h"  // the laptop's cameras
#include "coop/interactables/laptop_buffer_sync.h"  // the PC buffer quad lane
#include "coop/interactables/sleepingbag_sync.h"  // client fold/unfold verbs run on the host's source prop
#include "coop/interactables/floppy_slot_entry.h"
#include "coop/interactables/mirror_slot_entry.h"
#include "coop/interactables/floppy_slot_sync.h"
#include "coop/interactables/floppybox_sync.h"  // the disc crate LIFO lane
#include "coop/props/container_contents_sync.h"  // the world-container GObjStack slice
#include "coop/props/mic_repeater_gate.h"     // the repeater toy's stream is each machine's own
#include "coop/props/prop_save_data.h"            // the record lane
#include "coop/props/record_bulk_sink.h"          // the bulk transfer's record type
#include "coop/props/record_feeder.h"            // the per-peer feeder of a key too big for the blob lane
#include "coop/props/prop_food_state.h"  // the food family's live state and who authors it
#include "coop/props/prop_record_refresh.h"  // a drive box or reel case republishes its record in place
#include "coop/interactables/signal_catch_sync.h"
#include "coop/interactables/signal_sync.h"
#include "coop/player/movement_ledger.h"
#include "coop/player/run_end_travel.h"
#include "coop/player/local_body.h"  // skins: local first-person body owner
#include "coop/player/nameplate.h"  // plate-pref session wiring (Install)
#include "coop/player/nick_color.h"  // nick-color session wiring (Install)
#include "coop/creatures/orb_authority.h"    // the black orb's encounter, judged by the host
#include "coop/world/ufo_sync.h"             // the ambient UFOs: the host's paths and the Midas run
#include "coop/props/prop_act_state.h"  // a state family's prop (a chest, a hive) is the host's on every peer
#include "coop/props/prop_act_fire.h"  // fire is the host's on every peer
#include "coop/props/prop_act_fire_ask.h"  // a client's light on a prop is asked of the host
#include "coop/props/prop_act_health.h"  // a prop's health crosses
#include "coop/props/prop_act_switch.h"  // a beacon whose copy did not take the host's state is offered it again
#include "coop/props/prop_act_vending.h"  // a vending class listed after the install is declared the state kind's
#include "coop/props/prop_act_curio.h"  // a woken furfur altar's light goes out after its flash
#include "coop/custom_picture/custom_picture_names.h"  // a custom picture's file name is the host's
#include "coop/props/roomba_sync.h"           // the robot cleaner: the host drives it and owns its switch
#include "coop/props/fireext_thrust_sync.h"  // an extinguisher in runaway thrust: the host's
#include "coop/props/dingus_sync.h"            // the dingus found once for every player
#include "coop/player/puppet_identity.h"  // a puppet's touch never runs this machine's player's effects
#include "coop/player/sleep_rest.h"
#include "coop/player/hunger_share.h"  // the host's shared-hunger rule on this peer's own player
#include "coop/player/nightmare_roll.h"
#include "coop/player/level_visit.h"
#include "coop/player/puppet_hide.h"
#include "coop/player/puppet_passenger.h"
#include "coop/player/chair_seat.h"
#include "coop/player/puppet_seat.h"
#include "coop/player/sleep_sync.h"
#include "coop/creatures/wisp_attack_sync.h"  // Killer Wisp coop: the host's pick, close and relay
#include "coop/world/sleep_events.h"
#include "coop/creatures/wisp_grab_hold.h"  // Killer Wisp: grab-window body placement (per-slot/full teardown)
#include "coop/creatures/wisp_tear_mirror.h"  // Killer Wisp coop: victim kill + tear mirror
#include "coop/session/pause_guard.h"  // coop no-pause invariant (ESC pause froze clients)
#include "coop/items/player_inventory_sync.h"  // per-player inventory (host file scaffold)
#include "coop/items/player_profile_stream.h"  // the news of a hand-over, sent again until taken
#include "coop/player/stat_orders.h"  // an admin's orders to a player's stats: the kept session, the tokens answered Left
#include "coop/voice/voice_chat.h"
#include "coop/element/bind_wait.h"  // OnSlotLeft / Clear: the messages held for a deferred bind
#include "coop/element/death_seam.h"  // an element's end of play, handed to the lanes that subscribed
#include "coop/element/registry.h"  // ReportIfDue, ReportBandPeaksAtSessionEnd
#include "coop/net/net_clock.h"  // NowMs: the id bands' pacing
#include "coop/props/host_spawn_watcher.h"  // the host catches its world's births at their spawn's finish
#include "coop/props/prop_drop_intent.h"  // client-place -> host-auth keyed-prop DROP INTENT
#include "coop/props/prop_throw.h"        // the game's own throw, seen at throwShit and numbered
#include "coop/props/remover_request.h"  // the tool gun's remover as a request the host performs
#include "coop/cheats/cheat_request.h"  // the host's cheat tools, and a player's request for one
#include "coop/cheats/cheat_rights.h"   // who may use the Sandbox menu and the cheats
#include "coop/cheats/sandbox_gate.h"   // a client without the right does not use the Sandbox menu
#include "coop/player/hit_intent.h"  // a client's hit on a host entity as an intent the host judges
#include "coop/props/prop_damage_gate.h"  // a client never decides the damage of a prop it does not author
#include "coop/props/container_act_host.h"  // a client's take of a record out of a world container, judged and held on the host
#include "coop/props/container_act_request.h"  // a client's take of a record out of a world container, asked of the host first
#include "coop/props/pack_handover.h"  // a backpack a guest put on, filed from the host's news
#include "coop/props/prop_act_snowman.h"  // the snowmen that stood before the host's session
#include "coop/props/prop_act_erie.h"  // a client's unanswered feed of the Erie gives its item back
#include "coop/props/prop_act_host.h"  // a client's take or use of a shared prop, judged and committed on the host
#include "coop/props/prop_act_request.h"  // a client's take or use of a shared prop, asked first and replayed on a grant
#include "coop/props/snack_act.h"  // a snack's use: the host's marked snacks published once each, the spill hook
#include "coop/props/prop_spawn_authoring.h"  // a PLAYER's spawn verb vs the world's own spawns
#include "coop/creatures/kerfur_convert.h"  // host-authoritative kerfur on/off conversion (the dupe fix)
#include "coop/creatures/kerfur_command.h"  // host-authoritative kerfur menu command relay, serving the requester
#include "coop/creatures/kerfur_command_seat.h"  // the one seat where an Omega's radial command is decided, on every route
#include "coop/creatures/kerfur_command_wire.h"  // a kerfur command's chunks, dropped with the peer that sent them
#include "coop/creatures/kerfur_command_answer.h"  // a consumed-held answer owed to a peer that left
#include "coop/requester_feedback/requester_feedback.h"  // what a verb the host runs for a client shows that client: the desk and the kerfur command both hold on it
#include "coop/creatures/kerfur_convert_host.h"  // the host half of the kerfur conversion: its queue, served each tick
#include "coop/creatures/kerfur_entity.h"  // the stable-KerfurId authority table
#include "coop/creatures/kerfur_form_assembler.h"  // script-body gate consumer (observe-only + containment counter)
#include "coop/world/vent_crawler_sync.h"
#include "coop/props/prop_hold_claim.h"
#include "coop/props/bucket_sync.h"
#include "coop/props/prop_can_state.h"
#include "coop/interactables/desk_short_sync.h"
#include "coop/world/world_sound_sync.h"
#include "coop/interactables/atv_passenger.h"
#include "coop/interactables/atv_passenger_judge.h"
#include "coop/interactables/atv_riders.h"
#include "coop/interactables/garbage_bin_sync.h"
#include "coop/props/container_break.h"
#include "coop/props/saw_cut_host.h"
#include "coop/props/hacksaw_cut.h"
#include "coop/props/prop_food_sync.h"
#include "coop/player/hand_record_sync.h"  // a held item's own record on its hand mirrors
#include "coop/items/item_contents.h"  // the host's count of the items a player owns
#include "coop/world/cover_sync.h"  // the desk's back plates and the stations' doors are the host's
#include "coop/props/fireext_sync.h"  // a fire extinguisher's foam shown on every peer, and a client's damage asked of the host
#include "coop/props/miner_sync.h"            // a GPU mining rig: its counts and points are the host's
#include "coop/props/wire_sync.h"             // a wire is the host's: drawn, cut
#include "coop/world/plant_gate.h"  // the plant bodies a client refuses: its counts end with the session
#include "coop/interactables/woodchipper_gate.h"  // the chipper bodies a client refuses: its counts end with the session
#include "coop/world/plant_sync.h"
#include "coop/props/prop_tool_flags.h"
#include "coop/world/media_device_sync.h"
#include "coop/props/prop_stick_sync.h"  // wall-attachable stick mirror (camera-on-wall)
#include "coop/props/child_prop_break.h"  // a level building's own prop breaks on every machine
#include "coop/props/prop_pry_host.h"  // the host's judge of a client's pry
#include "coop/props/prop_pry_sync.h"  // a crowbar's pry of a prop with no wall-attach component
#include "coop/props/velocity_stick.h"  // a thrown blade's stick, the host's
#include "coop/props/garbage_gun_sync.h"  // a client's garbage gun, asked of the host
#include "coop/props/hand_tool_show.h"  // a held tool's flame and crank, seen by all
#include "coop/dev/cleanup_trace.h"  // the props clean-up calls, named as each runs when the row is set
#include "coop/dev/dev_lanes.h"  // the developer drills, probes and selftests, wired in one place
#include "coop/dev/perf_probe.h"
#include "coop/save/join_window_baseline.h"  // the connect edge's removes and position corrections
#include "coop/save/save_transfer.h"
#include "coop/object_content/content.h"  // the object-content lane
#include "coop/content_fetch/content_fetch.h"  // a file asked for by its hash
#include "coop/content_policy/host_list.h"  // the end of a host's list, owed to a joiner
#include "coop/content_policy/policy.h"  // what this client takes of a host's custom content
#include "coop/session/join_beacon.h"
#include "coop/interactables/grime_decal_drain.h"
#include "coop/world/bury/bury_host.h"  // the host's mounds: a leaver's rows
#include "coop/world/bury/bury_sync.h"  // the host's mounds
#include "coop/interactables/grime_sync.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/interactables/atv_part_intent.h"  // a client's work on an ATV's wheels and spare
#include "coop/interactables/atv_wash.h"  // a wash of an ATV another machine syncs
#include "coop/interactables/atv_sync.h"
#include "coop/interactables/drone_sync.h"
#include "coop/items/coingun_sync.h"
#include "coop/items/order_sync.h"
#include "coop/world/spawner_roll_intent.h"
#include "coop/world/explosion_sync.h"
#include "coop/shots/rpg_sync.h"
#include "coop/shots/shot_copies.h"
#include "coop/shots/shot_fire_body.h"  // the guns' fire bodies: numbered, and their shot actors held
#include "coop/world/explosion_parking.h"
#include "coop/world/spill_sync.h"
#include "coop/world/firefly_sync.h"
#include "coop/items/inventory_pickup_sync.h"
#include "coop/comms/chat_rich.h"  // RunSelftest
#include "coop/comms/chat_sync.h"
#include "coop/comms/ping.h"
#include "coop/commands/command_sync.h"
#include "coop/moderation/cremate.h"  // the /cremate trips: listeners, the pump, a leaver, the session end
#include "coop/player/puppet_events.h"  // RunSelftest
#include "coop/interactables/upgrade_sync.h"
#include "coop/interactables/turbine_sync.h"
#include "coop/world/flood_sync.h"   // the basement flood, the host's
#include "coop/interactables/atv_spawn_ask.h"  // a client's spawn-menu ATV, the host's to make
#include "coop/world/soltomia_sync.h"   // the garage Soltomia on every machine
#include "coop/creatures/kerfur_dress_sync.h"   // an Omega's outfit and its pat
#include "coop/world/sound_relay.h"   // a player's own sounds at a place
#include "coop/props/printer_sync.h"            // a 3D print and its printed object
#include "coop/world/holiday_sync.h"   // the world's holidays are the host's: a client's setJolly and its ATVs
#include "coop/props/glowstick_sync.h"   // a glowstick stuck to a surface, on every peer
#include "coop/interactables/generator_sync.h"   // a portable generator's fuel and on/off, the host's
#include "coop/interactables/woodchipper_sync.h"
#include "coop/interactables/atv_gate.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/interactables/keypad_sync.h"
#include "coop/world/sky_sync.h"
#include "coop/world/time_sync.h"
#include "coop/interactables/window_draw_stream.h"
#include "coop/interactables/surface_wash.h"  // how clean a sink, a toilet and a shower are
#include "coop/interactables/window_sync.h"
#include "coop/session/world_load_episode.h"
#include "coop/interactables/garbage_sync.h"
#include "coop/props/pile_look.h"
#include "coop/props/prop_end.h"
#include "coop/props/trash_channel.h"
#include "coop/player/local_streams.h"  // LastHeldActor
#include "coop/player/puppet_carry_drive.h"
#include "coop/dev/clump_drill.h"  // [dev] CostScope: the clump drill's timing of the trash tick
#include "coop/props/clump_birth.h"  // a garbage clump the game births of no pile: its id and spawn in its birth frame (the watcher family)
#include "coop/props/trash_clump_pose_stream.h"
#include "coop/props/trash_roll.h"
#include "coop/props/prop_drive_host.h"    // HOST: the props a hook drags, streamed while they move
#include "coop/props/prop_syncer_host.h"   // HOST: judge a syncing client's rows
#include "coop/props/self_end.h"  // a prop that ends by its own act ends on the host
#include "coop/props/prop_park.h"  // the parks' held Characters, given back at session end
#include "coop/props/rider_hold.h"  // the holds on welded Characters' movement, released last
#include "coop/props/trash_collect_sync.h"
#include "coop/props/hand_give.h"
#include "coop/props/trash_native_hold.h"  // the load catch on the join's save spawns
#include "coop/items/broom_stroke.h"
#include "coop/props/pack_trash_intent.h"
#include "coop/interactables/verb_lanes.h"  // the interactable lanes on a device's own verbs, at the script gate
#include "coop/creatures/kerfus_lanes.h"  // the plain kerfur: its brain on the host, its state and drive, its verbs
#include "coop/creatures/served_player.h"  // an actor the host runs for a client reads that client as its player
#include "coop/world/storm_target.h"       // one lightning roll, one player
#include "coop/world/rod_strike.h"          // a guest's lightning rod strikes the host's world
#include "coop/world/weather_lightning.h"  // one strike for every player, a show only on a client
#include "coop/items/broom_push.h"
#include "coop/save/save_block.h"
#include "coop/save/save_button_disable.h"
#include "coop/save/save_notice.h"
#include "coop/props/grab_observer.h"
#include "coop/player/item_activate.h"
#include "coop/player/cremator_hit.h"
#include "coop/player/player_damage.h"
#include "coop/player/puppet_gravgun.h"  // a puppet's gravity gun component shoots for no one here
#include "coop/player/puppet_cremation.h"
#include "coop/player/player_hit.h"
#include "coop/session/player_handshake.h"  // TickSkinConverge
#include "coop/net/session.h"
#include "coop/building/roll_ask.h"  // a guest's lay and take-up of a rug or poster
#include "coop/building/building_join.h"  // and the pieces the host lost since its save was cut
#include "coop/building/building_lifecycle.h"  // the building lane's install and tick
#include "coop/world/shared_births.h"  // a guest's game bears no shared birth of its own
#include "coop/creatures/creature_show_copy.h"  // what a host creature showed, on its mirror
#include "coop/creatures/creature_show_host.h"  // what a host creature shows, sent
#include "coop/creatures/family_prop.h"  // the creature families on the prop lanes
#include "coop/creatures/murderfur_host.h"  // the host's murder kerfur, streamed
#include "coop/creatures/murderfur_hunt.h"  // whom the host's murder kerfur hunts
#include "coop/creatures/npc_adoption.h"
#include "coop/creatures/kerfur_prop_adoption.h"
#include "coop/creatures/npc_mirror.h"
#include "coop/creatures/npc_ride.h"  // the ATV rides it holds end with the session
#include "coop/creatures/npc_sync.h"
#include "coop/creatures/creature_class.h"
#include "coop/world/world_actor_sync.h"  // non-Character event-actor transform mirror (sibling of npc_sync)
#include "coop/creatures/piramid_sync.h"  // piramid event choreography lane (mirror brain refused at the gate + PyramidGather)
#include "coop/creatures/geom_octa_sync.h"  // the Geom Octa's lane: its host decisions and each peer's look, observed
#include "coop/creatures/geom_octa_relay.h"  // the Geom Octa's lane, the client's half: the host's decisions replayed
#include "coop/player/players_registry.h"
#include "coop/props/prop_lifecycle.h"
#include "coop/props/pile_spawn_bind.h"       // OnDisconnect: a client's own parked clumps go back to the game
#include "coop/props/prop_element_tracker.h"  // reseed hub consumer install + drain
#include "coop/props/prop_snapshot.h"
#include "coop/props/remote_prop.h"
#include "coop/props/remote_prop_spawn.h"
#include "coop/props/join_membership_sweep.h"  // the join claim and sweep
#include "coop/world/alarm_sync.h"  // base radar alarm shared-world toggle
#include "coop/interactables/serverbox_sync.h"  // host-authoritative signal-server sim state
#include "coop/interactables/server_upgrade_sync.h"  // the servers' physical upgrades
#include "coop/interactables/world_repair.h"  // the whole-world repair buttons are the host's
#include "coop/interactables/door_dent_sync.h"
#include "coop/creatures/roach_sync.h"  // host-authoritative roach-infestation mirror
#include "coop/props/scoop.h"  // a shovel's or rake's dig at a trash pile or a grave is the host's
#include "coop/creatures/erie_sync.h"  // the Erie family's world actors: the host's standing ones
#include "coop/creatures/owner_entity_sync.h"
#include "coop/creatures/npc_mirror_brain.h"  // a parked family's mirror runs none of its Blueprint graph
#include "coop/creatures/wisp_field.h"  // the blue wisp's field takes a machine's own player alone
#include "coop/creatures/wisp_touch.h"  // a coloured wisp's touch of a guest
#include "coop/creatures/krampus_stab.h"  // the Krampus's stab of a guest
#include "coop/creatures/follower_host.h"  // the following Ariral's robbery and punch of a guest
#include "coop/creatures/creature_carry.h"  // what a host's creature carries moves on the guests
#include "coop/creatures/creature_shove.h"  // and what its shove moved
#include "coop/creatures/let_go_request.h"  // a guest asked to let go of what they hold
#include "coop/creatures/gun_thief_host.h"  // the Ariral that steals the gun
#include "coop/creatures/walker_lanes.h"  // the walking mannequin: its brain refused on a client, its claim, state and gaze
#include "coop/items/hook_anchor.h"
#include "coop/items/hook_sync.h"  // the hook lane: owner-phase stream, mirrors, the tick park
#include "coop/world/ground_hose_sync.h"
#include "coop/world/light_string_sync.h"
#include "coop/world/spill_sync.h"
#include "coop/world/weather_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/walk_timer.h"  // per-sync [WALK-TIME] attribution (diagnostic)
#include "coop/items/hotbar_icon_edge.h"
#include "coop/world/fridge_knock_sync.h"  // the basement fridge's knocks are the host's
#include "coop/world/screen_visit_sync.h"  // the main desk's TARDIS and toilet Duende
#include "coop/world/flesh_rain_sync.h"    // the host's flesh rain on every player
#include "coop/world/skele_chair_sync.h"   // the skeleton in the centre chair for every player
#include "coop/interactables/woodchipper_chip_sync.h"
#include "coop/photo/photo_flash_sync.h"
#include "coop/props/craft_sync.h"  // a workbench's crafting is the host's
#include "coop/props/detector_sync.h"  // a metal detector's beep and pulse, every player's
#include "coop/interactables/cremator_fuel.h"  // the cremator's fuel, valve and nozzle are the host's
#include "coop/props/bucket_pour.h"  // a client's tipped bucket pours on the host

namespace coop::subsystems {

void InstallLoadWatchers(coop::net::Session& session) {
    coop::creature_class::MakeNames();  // a creature is told by its class's name from the load window on
    coop::shared_births::Install();  // a guest's game bears no shared birth of its own, from the load window on
    coop::comp_sync::Install(&session);  // the refiner's decode: the host's machine alone, a joiner's restore refused
    coop::bury_sync::Install(&session);  // a client's game mints no mound once its world is announced: the choke's watches, from the load window on
    coop::player_hit::Install(&session);  // the session the host's hit deliveries send through
    coop::shots::rpg::Install();  // the RPG's poses and laser: a replaced slot's copies end before its shots are forgotten
    coop::shots::Install(&session);  // the guns' fire-body watches, both roles, from the load window on
    coop::explosion_sync::Install(&session);  // the birth seam on every Blueprint deferred spawn: a client's own explosions dissolve, from the load window on; also the request lane's session and client watches
    coop::explosion_parking::Install(&session);  // the explosion copy's parking watches: the four verbs, the rune check, the force narrowing (client session only)
    coop::weather_lightning::Install(&session);  // a strike a joiner's own load bears must not run whole: the mute, from the load window on
    coop::rod_strike::Install(&session);  // a guest's lightning rod: its use and its strike
    coop::world_load_episode::InstallReplayWatch(session);
    coop::trash_native_hold::Install(&session);  // the join load's clumps held still at their spawn: a catch installed with the world would arm after the load
    coop::spawner_roll_intent::Install(&session);  // a client's spawner rolls refused at birth, from the load window on
    coop::walker_lanes::Install(session);  // the walking mannequin: a client's copy never thinks, the host claims it and answers its gaze, a client's gaze goes to the host
    coop::dingus_sync::Install(&session);  // the dingus found: the watch on its touch, and the host's birth subscription ahead of the census seed
    coop::atv_gate::Install(&session);  // an ATV's acts at their own functions, from the load window on
    coop::kerfur_dress_sync::Install(&session);  // an Omega's outfit: the watch on its updateDrip, from the load window on
    coop::printer_sync::Install(&session);  // a 3D print: a client's press, its parked printer and the host's job, watched from the load window on
    coop::holiday_sync::Install(&session);  // a client's setJolly takes the host's holidays, and its ATV's april1st: watched from the load window on
    coop::flesh_rain_sync::Install(&session);  // a joiner's save holds the host's own rain: its game refuses it at its begin play, from the load window on
    coop::mic_repeater_gate::Install();  // the repeater toy: a guest's microphone opens by their own press alone, from the load window on
}

void Install(coop::net::Session& session) {
    coop::grab_observer::Install();
    coop::prop_lifecycle::Install(&session);
    coop::prop_end::Install(&session);  // a local prop's end: retired and told as it happens
    coop::trash_channel::Install(&session);  // a carried clump's end
    coop::npc_sync::Install(&session);
    coop::world_actor_sync::Install(&session);  // non-Character event-actor mirror (its births are shared_births')
    coop::piramid_sync::Install(&session);  // piramid event choreography lane (the brain and reached-check watches by name at the script gate)
    coop::geom_octa_sync::Install(&session);  // the Geom Octa's lane: the [OCTA] watches (live once the class loads)
    coop::item_activate::Install(&session);  // flashlight
    coop::player_damage::Install(&session);  // the refusals on a peer's puppet: its impacts, damage, fire and hit verbs
    coop::puppet_gravgun::Install();  // a puppet's gravity gun component shoots for no one here
    coop::puppet_cremation::Install();  // a cremator never consumes a peer's puppet: it answers its crematorAction true
    coop::weather_sync::Install(&session);  // weather
    coop::interactable_sync::Install(&session);  // doors + lights + container lids
    coop::keypad_sync::Install(&session);  // the password keypads' index and wire (its own module)
    coop::time_sync::Install(&session);  // host-authoritative world clock (time-of-day / dark-world fix)
    coop::sky_sync::Install(&session);  // host-authoritative night-sky orientation, moon phase and eye
    coop::subsystems::power::Install(session);
    coop::atv_sync::Install(&session);  // ATV body pose (the syncer the host assigned streams a keyed pose)
    coop::atv_part_intent::Install(&session);  // a client's wheel and spare work: the four ATV_C watches
    coop::atv_wash::Install(&session);  // a wash of an ATV: the watch on ATV_C::cleanSponge
    coop::drone_sync::Install(&session);  // delivery drone body pose (host-authoritative singleton)
    coop::order_sync::Install(&session);  // delivery-drone economy: client->host shop-order forward
    coop::coingun_sync::Install(&session);  // the sell gun + host-minted coins
    coop::firefly_sync::Install(&session);  // peer-symmetric ambient firefly mirror (each peer captures+shares its own)
    coop::subsystems::world_events::Install(session);  // the ambient births, creatures and fixtures, the event cues, the scheduled and active events, the creature events
    coop::npc_mirror_brain::Install();  // a parked family's mirrors: the graph watches and the end of a mirror's mark
    coop::family_prop::Install(&session);  // the creature families on the prop lanes
    coop::murderfur_host::Install(&session);  // the host's murder kerfur streams by the prop drive
    coop::murderfur_hunt::Install(&session);  // and hunts whichever player it finds
    coop::creature_show_copy::Install(&session);  // the states held for a mirror go with the world
    coop::creature_show_host::Install(&session);  // the spawn sends, the marked runs, the births
    coop::wisp_field::Install(&session);  // the blue wisp's field: each machine lifts its own player
    coop::wisp_touch::Install(&session);  // the other wisps' touch of a guest: the host sees it, the guest runs it
    coop::krampus_stab::Install(&session);  // the Krampus stabs the guest who walked into him, on the host
    coop::follower_host::Install(&session);  // the following Ariral's rob pass, decided for a guest on the host
    coop::creature_carry::Install(&session);  // what a host's creature carries: its end
    coop::creature_shove::Install(&session);  // the props a creature's shove moved
    coop::let_go_request::Install(&session);  // a guest asked to let go: the drop that answers, the creature's end
    coop::gun_thief_host::Install(&session);  // the gun-stealing Ariral beside a guest's gun, decided on the host
    coop::alarm_sync::Install(&session);  // base radar alarm shared-world toggle (a watch on runTrigger on both roles)
    coop::serverbox_sync::Install(&session);  // the server boxes' break state: the verbs run on the host, a client's repair sent there
    coop::server_upgrade_sync::Install(&session);  // the servers' upgrades: ops at the box's two verbs + host canonical
    coop::world_repair::Install(&session);  // the settings' repair of the whole world: a client's is refused
    coop::floppy_slot_sync::Install(&session);  // a disc-holding device's slot: host-canonical, a peer claims the outcome of its own insert or eject
    coop::floppy_slot_entry::Install(&session);  // the slot's overlap entry: no device swallows a disc still in transit out of one
    coop::mirror_slot_entry::Install(&session);  // no device's overlap takes a prop a remote player carries
    coop::orb_authority::Install(&session);  // the black orb's encounter is the host's: its begin and timeline watches
    coop::ufo_sync::Install(&session);  // the ambient UFOs fly the host's paths; the Midas run is relayed
    coop::prop_act_state::Install(&session);  // a treasure chest's, a bee box's and a switch's state is the host's on every peer
    coop::prop_act_fire::Install();  // fire is the host's: a peer's copy of a burning element runs none of its own
    coop::prop_act_fire_ask::Install(&session);  // a client's light on a prop is the host's to perform: the gate rows and the intent lane's session
    coop::prop_act_health::Install(&session);  // a prop's health: the damage writers mark it, the author sends it, a client's copy takes it
    coop::custom_picture::Install(&session);  // a custom picture's file name is the host's
    coop::content_fetch::Install(&session);  // the files asked for by hash: the File type and the host's queues
    coop::roomba_sync::Install(&session);  // the robot cleaner: a client refuses its tick and pickup, its switch is the host's
    coop::puppet_identity::Install();  // a puppet's touch of a grunt, a trigger box or a dream box acts on no machine's player
    coop::scoop::Install(&session);  // a shovel's or rake's dig at a trash pile or a grave is the host's
    coop::erie_sync::Install(&session);  // the Erie family's standing world actors, on the world-actor lane
    coop::roach_sync::Install(&session);  // roach infestation: host paged snapshots, client ordinal apply + consumption intents
    coop::owner_entity_sync::Install(&session);  // owner-entity lane: eyer per-peer owned + cross-peer display mirrors
    coop::hook_sync::Install(&session);  // hook lane: owner-phase stream + mirrors, and the ReceiveTick park they depend on
    coop::building_lifecycle::Install(&session);  // the walls, nails, posters and rugs: the host's rows, a joiner's adoption
    coop::inventory_pickup_sync::Install(&session);  // inventory-collect blip (PlaySound2D pre hook)
    coop::chat_rich::RunSelftest();  // the chat line parser on malformed and over-long text (un-gated, pure)
    coop::chat_sync::Install(&session);  // T-chat (the ui/chat/chat_bar send path)
    coop::ping::Install(&session);       // the marks a player sets on the world
    coop::command_sync::Install(&session);  // the chat input's `/` route: the host's own line, a client's request
    coop::moderation::cremate::Install();  // /cremate: the pose, burn-volume and lever listeners
    coop::puppet_events::RunSelftest();  // the life edges' truth table on pinned poses (un-gated, pure)
    coop::stat_orders::Install(&session);  // an admin's orders and queries of a player's stats: the session they are sent through
    coop::local_body::Install(&session);  // skins: local first-person body + SkinChange announce
    coop::local_body::Tick();  // applies the persisted skin to the local pawn + 1 Hz convergence
    coop::nameplate::Install(&session);  // plate-pref announce path (the `nameplate` row -> NameplateChange)
    coop::player_handshake::InstallNickRow(&session);  // a name changed during the session (the `net.nick` row)
    coop::nick_color::Install(&session);  // nick-color announce path + local-slot mirror refresh
    coop::turbine_sync::Install(&session);  // wind-turbine facing/spin mirror (host-auth ~1 Hz)
    coop::woodchipper_sync::Install(&session);  // the host's woodchippers
    coop::flood_sync::Install(&session);        // the basement's burst pipes and flood
    coop::atv_spawn_ask::Install(&session);     // a client's spawn-menu ATV, asked of the host
    coop::soltomia_sync::Install(&session);  // the garage Soltomia on every machine
    coop::glowstick_sync::Install(&session);    // a glowstick's stick, through its record
    coop::generator_sync::Install(&session);    // the host's portable generators
    coop::atv_host_sync::Install(&session);  // what of an ATV is the host's beyond its rig
    coop::upgrade_sync::Install(&session);  // a client's upgrade purchase is charged and written by the host
    coop::device_occupancy::Install(&session);  // enterable-device occupancy (busy claim + E deny gate)
    coop::notebook_sync::Install(&session);  // a notebook editor's page text rides the prop record lane: the editor's commit and the close
    coop::console_state_sync::Install(&session);  // signal-catcher state mirror (sky signals + desk + dish aim)
    coop::signal_catch_sync::Install(&session);  // the signal-catch consume replay (dish slew + downloader arm on every peer)
    coop::subsystems::devices::Install(session);  // the PC's tab, its cameras, its power, the reset of its parts, the portable PC's lid
    coop::sleepingbag_sync::Install(&session);  // sleepingbag transitions use host-authored prop births
    coop::laptop_buffer_sync::Install(&session);  // the PC buffer quad
    coop::floppybox_sync::Install(&session);  // the disc crate stack
    coop::props::record_feeder::Install(&session);  // the feeder's connection handles, backlog test and bulk sender
    coop::prop_save_data::Install(&session);  // the record lane registers with the feeder
    coop::props::record_bulk_sink::Install(&session);  // the record type of the bulk transfer: a record or contents past the blob ceiling
    coop::props::record_feeder::RunSelftest();  // dirty marks, stickiness, the endings' classes, the latch, the handle keys (un-gated, pure)
    coop::props::container_contents_sync::Install(&session);  // container contents
    coop::props::prop_record_refresh::Install(&session);  // drive box + reel case republish their own record
    coop::vent_crawler_sync::Install(&session);  // the crawl's start, for a client's sounds
    coop::prop_throw::Install();  // the game's own throw, seen at throwShit
    coop::bucket_sync::Install(&session);  // a mop bucket's water and a concrete bucket's concrete: the host's rows
    coop::props::prop_can_state::Install(&session);  // a canned food's lid and contents: its record on a change
    coop::sound_relay::Install(&session);       // a player's own sounds at a place (a melee hit)
    coop::desk_short_sync::Install(&session);  // the base computer's short circuit is the host's
    coop::world_sound_sync::Install(&session);  // the sky's two sounds, a faucet's click
    coop::atv_riders::Install(&session);  // a remote driver's body in the seat, the kerfurs a client's seat calls
    coop::atv_passenger_judge::Install();  // the host: a dead or a fallen rider gives up its seat
    coop::atv_passenger::Install(&session);  // the local rider: a client asks for a passenger seat and sits in it on the accept
    coop::puppet_passenger::Install();  // a remote rider's body in its passenger seat, on every other peer
    coop::chair_seat::Install(&session);  // a player's own sit on a chair or a sofa, for every other peer
    coop::garbage_bin_sync::Install(&session);  // what a garbage container holds, and its pickup, are the host's
    coop::props::container_break::Install(&session, &coop::props::saw_cut_host::Cut);  // a client's break and cut are the host's
    coop::props::hacksaw_cut::Install(&session);  // a client's saw asks the host before its cut completes
    coop::props::prop_food_sync::Install(&session);  // a world food's one author, the host
    coop::hand_record_sync::Install(&session);  // a held item's record: its owner sends it, each mirror takes it
    coop::item_contents::Install(&session);  // what a player's items hold is the host's count, by the item's key
    coop::cover_sync::Install(&session);  // the desk's plates and the stations' doors: a client's changes are asked of the host
    coop::fireext_sync::Install(&session);  // an extinguisher: a spray is told the host, a client's damage asks it, every peer shows the foam
    coop::miner_sync::Install(&session);  // a mining rig: a client refuses its tick, its uses and claims are asked of the host
    coop::wire_sync::Install(&session);  // a wire: a client's drawing and cut are asked of the host
    coop::plant_sync::Install(&session);  // the host runs every plant
    coop::media_device_sync::Install(&session);  // a placed radio's track and play state
    coop::props::prop_food_state::Install();  // the food family claims its own live state off the record lane
    coop::subsystems::desk::Install(session);
    coop::oven_progress_sync::Install(&session);  // the oven's screws and lid: each screen's bits, merged
    coop::email_sync::Install(&session);  // meadow-PC email mirror (watermark -> chunked rows -> addEmail)
    coop::signal_sync::Install(&session);  // desk signal-library mirror (savedSignals_0 shadow/diff)
    coop::meadow_db_sync::Install(&session);  // meadow-DB mirror (content-hash multiset + id-preserving replay)
    coop::voice_chat::Install(&session);  // proximity voice chat (opus over the session; PTT X)
    coop::window_sync::Install(&session);  // base-window dirt scalar (the "main huge window")
    coop::surface_wash::Install(&session);  // a sink's, a toilet's and a shower's cleanliness
    coop::window_draw_stream::Install(&session);  // the bay window's draw stream
    coop::grime_sync::Install(&session);  // surface grime (walls/ceiling/floor dirt decals)
    coop::broom_stroke::Install(&session);  // a client's broom stroke is run by the host, with what the client's stroke read
    coop::pack_trash_intent::Install(&session);  // a client's bagging of a pile is run by the host
    coop::requester_feedback::Install(&session);  // the hint, gloss and sound seams a verb the host runs for a client is held to (the desk's press and the kerfur command wait on Ready)
    coop::verb_lanes::Install(session);  // drone console, doors, light groups, keypads: each on its own verbs
    coop::broom_push::Install(&session);  // a host's broom push streams what it moves
    coop::trash_collect_sync::Install(&session);  // the chipPile grab observer (the use-press PRE observer, then a PropDestroy by eid)
    coop::clump_birth::Install();  // the watcher family: a clump born of no pile gets its id and its roll in its birth frame (HOST)
    coop::garbage_sync::SetSession(&session);
    coop::garbage_sync::Install();  // garbage
    coop::dev::dev_lanes::Install(session);  // [dev] the drills', probes' and selftests' installs (each a no-op unless its knob is set)
    coop::host_spawn_watcher::Install(&session);  // HOST: the world's births, expressed at their spawn's finish
    coop::prop_spawn_authoring::Install(session.role() == coop::net::Role::Client);  // the menu's spawn verb: CLIENT tells a PLAYER's spawn from the world's own (read by the seam below); both refuse what the mode does not allow
    coop::prop_drop_intent::Install(&session);  // CLIENT FinishSpawn post-hook (chains after host_spawn_watcher's) -> place detect -> host DROP INTENT
    coop::self_end::Install(&session);  // a guest's flare, mine or impostor ends on the host
    coop::kerfur_entity::SetSession(&session);  // the stable-KerfurId authority table: the session for the host id-allocation role gate and the broadcasts
    coop::kerfur_convert::Install(&session);  // host-authoritative kerfur on/off conversion (a client's verb refused -> request; the host's verb converges at its return)
    coop::served_player::Install(&session);  // HOST: the player-0 read seams the next two lanes serve through
    coop::storm_target::Install(&session);  // HOST: each lightning roll around one player
    coop::kerfus_lanes::Install(session);  // the plain kerfur: a client refuses its brain and its verbs, the host sends its state
    coop::kerfur_command::Install(&session);  // host-authoritative kerfur menu relay, serving the requester
    coop::kerfur_command_seat::Install(&session);  // the actionName watch: a relayed radial command is cancelled where it is picked and sent to the host (CLIENT) or handed back (HOST)
    coop::remover_request::Install(&session);  // CLIENT: the remover press becomes a request (init watch); HOST: its judge
    coop::cheats::Install(&session);  // a panel's cheat runs here on the host, or goes to it from a client as a request
    coop::cheats::rights::Install(&session);  // HOST: the Players page asks by slot who may use the menu and cheats
    coop::cheats::sandbox_gate::Install(&session);  // CLIENT: without the host's right the Sandbox menu, the cheat menu and the toolgun are refused
    coop::hit_intent::Install(&session);  // CLIENT: a swing that hit a host entity's mirror becomes an intent (addDamage watch); HOST: its judge
    coop::props::prop_damage_gate::Install(&session);  // CLIENT: the impactDamage and fireDamage watches cancel the damage of a prop this client does not author
    coop::props::container_act_host::Install(&session);  // HOST: the judge of a client's take of a record out of a world container
    coop::prop_act_host::Install(&session);  // HOST: the judge of a client's take or use of a shared prop
    coop::props::container_act_request::Install(&session);  // the take watch (CLIENT asks the host first); CLIENT: takes its answer and replays a grant
    coop::props::pack_handover::Install(&session);  // CLIENT: takes the news of a hand-over
    coop::prop_act_request::Install(&session);  // the six take-or-use watches (CLIENT asks the host, HOST honours a reservation); CLIENT: the host's answer, and the replay of a grant
    coop::kerfur_form_assembler::Install(&session);  // script-body gate consumer: watch the conversion verbs
    coop::prop_hold_claim::Install(&session);  // one hold per keyed prop or printed object: the host keeps the first and refuses a second
    coop::prop_tool_flags::Install(&session);  // the toolgun's prop-properties tool: tool_propProps_C's init watched
    coop::prop_stick_sync::Install(&session);  // wall-attachable stick mirror (camera-on-wall -- commit observer -> PropStickState; receiver replays forceStick)
    coop::nightmare_roll::Install(&session);  // a client's nightmare roll at the host's pace
    coop::level_visit::Install(&session);  // a clip's trip to another map is the clipping player's alone
    coop::child_prop_break::Install(&session);  // a bunkhouse door's break: the broken and fireDamage watches
    coop::prop_pry_sync::Install(&session);  // a pried plank or radiator: the crowbarOpen watch
    coop::velocity_stick::Install(&session);  // a thrown blade's stick: the velocityStuck watches
    coop::garbage_gun_sync::Install(&session);  // a client's garbage gun clump is made by the host
    coop::hand_tool_show::Install(&session);  // a held tool's verbs watched, its state and cues shown on the mirrors
    coop::sleep_events::Install(&session);  // the eventer's sleep events: a client's wake and nightmare take them too
    coop::sleep_sync::Install(&session);  // who rests: each peer's rest state (client -> host -> clients) and the host's sleeping flag
    coop::sleep_rest::Install(&session);  // a rest at the native rate (a client's, or the host's by world.sleep_speedup): the sleep watches, and the factor on the body and effects
    coop::hunger_share::Install();  // the host's shared-hunger rule: written at the roster's and the rule's changes, a new body and an effect's end
    coop::wisp_attack_sync::Install(&session);  // Killer Wisp coop: the reach and scan watches, the host's pick and relay
    // The per-player inventory installs at session start, pre-world: this install runs at
    // world-up, but the apply-blob receiver and the pre-materialise save hook must be live before
    // the join's world loads. Its tick and per-slot hooks below stay.
    coop::balance_sync::SetSession(&session);  // shared host-authoritative balance
    coop::spill_sync::Install(&session);  // the host's spilled liquids
    coop::ground_hose_sync::Install(&session);  // the host's garden hoses
    coop::light_string_sync::Install(&session);  // the host's hung strings of lights
    // The client world-save block: registers its gate on the one save detour, in every
    // role (the gate reads the role when a save fires; a host's save passes and is reported).
    coop::save_block::Install(&session);
    // Grey out the client pause menu's Save button; a no-op on the host.
    coop::save_button_disable::Install(&session);
    coop::save_notice::Install(&session);  // the host's world saves: a chat line on every peer, the save animation on a client
    coop::fridge_knock_sync::Install(&session);  // the basement fridge's knocks are the host's
    coop::screen_visit_sync::Install(&session);  // the main desk's visitors: the TARDIS's appear and the Duende's birth
    coop::skele_chair_sync::Install(&session);  // the skeleton in the centre chair for every player
    coop::woodchipper_chip_sync::Install(&session);  // a woodchipper's chipping on every peer
    coop::photo_flash_sync::Install(&session);  // a camera's shutter and flash on every peer
    coop::door_dent_sync::Install(&session);  // a hit door's leaves stand where the host's do
    coop::craft_sync::Install(&session);  // a workbench's crafting is the host's
    coop::detector_sync::Install(&session);  // a metal detector's beep and pulse, every player's
    coop::cremator_fuel::Install(&session);  // the cremator's fuel follows its own functions
    coop::bucket_pour::Install(&session);  // a client's tipped bucket pours on the host
    // The shutdown install and the window title are called from the boot timeline directly, not
    // here: they must work before the local player is possessed, since a player may close the
    // window on the splash.
}

void ClientConnectEdge(coop::net::Session& session) {
    coop::item_activate::QueueConnectBroadcastForSlot(0);
    coop::save_transfer::ClientNoteConnected();
    coop::content_policy::OnClientConnected();  // this process is a client now: the host's proved key is read, the gates follow its answers
    // The host always has a world: open our send gate toward it immediately (the gate exists for
    // host-to-joiner traffic).
    session.MarkSlotWorldReady(0, true);
}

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
    coop::broom_stroke::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's stroke rate goes with it
    coop::ping::OnPeerLeft(slot);                                  // and its mark
    coop::hand_record_sync::OnPeerLeft(static_cast<uint8_t>(slot));  // the leaver's hand record goes
    coop::item_contents::OnPeerLeft(static_cast<uint8_t>(slot));  // its held pour is dropped; its counts stay for a rejoin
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
    coop::served_player::OnPeerLeft(static_cast<uint8_t>(slot));  // robots serving the leaver read the host
    coop::murderfur_hunt::OnPeerLeft(static_cast<uint8_t>(slot));  // a murder kerfur that hunted the leaver chooses again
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

void TickGameplay(coop::net::Session& session, bool isConnected, bool isHost) {
    namespace PP = coop::dev::perf_probe;
    // Per-tick drains for subsystems that retry until the reliable channel accepts a queued
    // connect-time broadcast, and apply per-peer payloads that arrived before the puppet spawned.
    // A cheap early return when nothing is pending.
    { PP::Scope _s{PP::Bucket::ItemConnect};   coop::item_activate::TickConnect(); }
    { PP::Scope _s{PP::Bucket::WeatherConnect}; coop::weather_sync::TickConnect(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:shots"}; coop::shots::Tick(); if (session.running()) coop::shots::rpg::Tick(session); coop::shots::copies::Tick(); }  // a fire body that lost its post is closed; before the blasts, so a shot is served first; the RPG's poses after the reports they belong to, the copies after the poses
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:explosion"}; coop::explosion_sync::Tick(); }  // the explosion classes: reset at a world change, resolved until all three are; the request lane's source classes (client) and its host queues
    // The ends of play the engine announced since the last tick, handed to the lanes that subscribed
    // before the hub's pass can complete: a pass prunes what has died from its consumers' indexes, and a
    // lane names an ended actor by its index (grime's position key).
    { PP::Scope _s{PP::Bucket::Interactable}; coop::element::death_seam::Drain(); }
    coop::element::Registry::Get().ReportIfDue(coop::net::NowMs());  // the id bands' live/peak line: a time compare until it is due
    // The walk timer logs each sync's call over a millisecond, so a heavy one names itself; the
    // perf-probe bucket covers the whole block. The shared pass over the object index serves every
    // index consumer, and runs before the consumers' ticks so a completed pass's fresh index is
    // visible in the same pump tick.
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:scan_hub"}; coop::element::scan_hub::Tick(); }
    // The steady prop re-seed consumer registers itself once; the budget drain carries its own
    // walk-time label.
    { PP::Scope _s{PP::Bucket::Interactable};
      coop::prop_element_tracker::InstallReseedScanConsumer();
      coop::prop_element_tracker::DrainReseedQueue(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:interactable"}; coop::interactable_sync::Tick(); }  // retry deferred door/light/container applies (still streaming in)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:keypad"}; coop::keypad_sync::Tick(); }  // a keypad state that arrived before its keypad was indexed
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:time"}; coop::time_sync::Tick(); }  // the world clock: the host hands the net thread a sample when one is due; the client applies at its cycle's own tick
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:sky"}; coop::sky_sync::Tick(); }  // night-sky: the eye gate's name (both roles), then the host's throttled push
    coop::subsystems::power::Tick();
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:atv"}; coop::atv_passenger_judge::Tick(); coop::atv_passenger::Tick(); coop::atv_sync::Tick(); coop::chair_seat::Tick(); }  // ATV: the passenger seats first, so the stamps carry a freed one; the host judges its own seat and grab, a client asks the host; the syncer streams its pose (host+client)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:drone"}; coop::drone_sync::Tick(); }  // delivery drone: host streams transform / client suppresses tick + mirrors
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:turbine"}; coop::turbine_sync::Tick(); }  // wind turbines: host ~1 Hz driver-float poll / client deferred-apply retry
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:woodchipper"}; coop::woodchipper_sync::Tick(); coop::soltomia_sync::Tick(); coop::kerfur_dress_sync::Tick(); }  // woodchippers: the host's intents and its changed chippers, the burn read once a second / the client's held states; the Omega outfit lane flushes its refusal log
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:generator"}; coop::generator_sync::Tick(); }  // portable generators: the host serves its senders' intents and sends the changes its watches announced / the client retries the states it holds
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:scoop"}; coop::scoop::Tick(); coop::erie_sync::Tick(); coop::prop_act_snowman::Tick(session); }  // a shovel's or rake's scoop: the host judges one queued ask a sender; the standing world actors of the Erie family and the snowmen are enrolled once
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:glowstick"}; coop::glowstick_sync::Tick(); }  // a glowstick's stick: the sticks a player ended published, the waits for a struck prop retried
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:atv_host"}; coop::atv_host_sync::Tick(); }  // the ATVs' fuel, health and modules
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:alarm"}; coop::alarm_sync::Tick(); }  // base radar alarm, BOTH roles: host broadcasts changes, client forwards its own
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:server"}; coop::serverbox_sync::Tick(); }  // the server boxes: the HOST's 1 Hz poll -> broadcast on change
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:server_upgrade"}; coop::server_upgrade_sync::Tick(); }  // a parked canonical, applied once the servers resolve
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:slot"}; coop::floppy_slot_sync::Tick(); }  // device slots: 1 Hz digest-gated poll -> HOST canonical, CLIENT claim
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"puppet_identity.settle"}; coop::puppet_identity::Tick(); coop::orb_authority::Tick(); coop::ufo_sync::Tick(); coop::roomba_sync::Tick(); coop::prop_act_switch::Tick(); coop::prop_act_vending::Tick(); coop::prop_act_curio::Tick(); }  // the per-world pointers follow the class set
    coop::dingus_sync::Tick();  // the class table; the host's dingus births read (a read of one atomic while none is queued); before the states below, so a found dingus is quiet before its music is read
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:prop_act_state"}; coop::prop_act_state::Tick(); }  // the state families: HOST tells the props it expressed with a state past the class default
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:prop_act_fire"}; coop::prop_act_fire::Tick(); coop::prop_act_fire_ask::Tick(); }  // a client's lights go out, the host serves each sender's queue
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:prop_act_health"}; coop::prop_act_health::Tick(); }  // the health watches settle; the props marked since the last tick are read once and sent by their author
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:roach"}; coop::roach_sync::Tick(); }  // roach infestation: HOST 4 Hz poll -> paged snapshots; CLIENT per-frame glide, 1 Hz look roll
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:owner_entity"}; coop::owner_entity_sync::Tick(); }  // owner-entity: 4 Hz own-pose stream + keepalive (ends come through the death seam)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:hook"}; coop::hook_sync::Tick(); }  // hook: one activeHook read, then a gated 4/20 Hz head poll only while a hook exists
    if (isHost) { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:explosion_coast"}; coop::explosion_parking::Tick(&session); }  // HOST: the props a blast flung, handed to the driven-prop channel (before its tick below; an empty list costs one size check)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:fireext_thrust"}; coop::fireext_thrust_sync::Tick(&session); }  // the extinguisher's names, then HOST: an extinguisher in runaway thrust, onto the driven-prop channel (returns at once when none is)
    coop::walker_lanes::Tick(session, isHost);  // the walkers: HOST claims the born ones into the drive stream (before the pump below); CLIENT hears its copies end and judges its gaze
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:prop_drive_host"}; coop::prop_drive_host::Pump(session, isHost); }  // the driven props, both roles: HOST judges a syncing client's rows, publishes the props that moved, closes the streams that rested (after the hook poll that feeds it); then both park + drive what the host streams (an empty set costs one size check)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:desk_short"}; coop::desk_short_sync::Tick(); }  // the desk short watch resolves its names, and the host serves the requests (an empty inbox costs one size check)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:garbage_bin"}; coop::garbage_bin_sync::Tick(); }  // the garbage containers: the host flushes the marks its watch made and replays to a joiner, a client applies the host's lists
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:container_break"}; coop::props::container_break::Tick(); }  // a client's break and cut requests, and the host's judgments
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:hacksaw_cut"}; coop::props::hacksaw_cut::Tick(); }  // a saw's cut is forgotten at a world change
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:prop_pry"}; coop::prop_pry_host::Tick(session); }  // HOST: judges one queued pry ask a tick a client (an empty queue costs one size check)
    coop::velocity_stick::Tick(session);  // HOST: judges the queued blade-stick asks (an empty queue costs one size check)
    coop::garbage_gun_sync::Tick(session);  // HOST: judges the queued garbage gun shots (an empty queue costs one size check)
    coop::hand_tool_show::Tick();  // a lit tool shown on a mirror built since (none lit costs one compare a slot)
    coop::child_prop_break::Tick();  // HOST: serves one queued swing a tick a client (an empty queue costs one size check)
    coop::vent_crawler_sync::Tick();  // a client's crawl sounds as their times come
    coop::bucket_sync::Tick();  // the host's rows of the buckets that changed, a client's asks
    coop::printer_sync::Tick();  // the host's printed objects and where they rest, and a client's mirrors of the host's job
    coop::props::prop_food_sync::Tick();  // the host's poll, the client's wait list
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:hand_record"}; coop::hand_record_sync::Tick(); }  // the owner's hand read and sent, the host's parked records judged, the mirrors written
    coop::item_contents::Tick();  // the bound of a held pour: one test while none is held
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:cover"}; coop::cover_sync::Tick(); }  // the host's asks and fresh plate prop, the client's put-back touch
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:fireext"}; coop::fireext_sync::Tick(); }  // the host's sprays' counts, every peer's rays and display of the other players' sprays
    coop::miner_sync::Tick();  // the host's owed states, the client's waiting ones
    coop::wire_sync::Tick();  // the host's waiting asks
    coop::plant_sync::Tick();  // the plants' poll
    coop::building_lifecycle::Tick();  // the building lane's retries, a joiner's waiting pieces too (counter compares while none waits)
    coop::roll_act::Tick();  // a guest's lay of a roll from its hand (one test while none is under way)
    coop::media_device_sync::Tick();  // the radios' poll
    coop::moderation::cremate::Tick();  // HOST: the begin-overlap watch until registered, then the trips' recorded events
    coop::dev::dev_lanes::TickDrills(session);  // [dev] the drills' and censuses' legs (a single read each when off)
    coop::player_damage::Tick();  // impact-entry PRE cancels lazy install (non-local bodies)
    coop::player_handshake::TickSkinConverge();  // heal a join-window deferred skin apply (~2 s throttle)
    coop::subsystems::devices::Tick(session);  // the PC, the signal catcher, the disc crate, the containers, the desk, the oven, the email and signal libraries, the meadow database and the refiner
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:voice"}; coop::voice_chat::Tick(); }  // voice frame pump (mic drain -> send; inbox -> jitter; positions; state edges)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:order"}; coop::order_sync::Tick(); }  // drone economy: host commits assembled client orders; the queue mirror's retry
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:coingun"}; coop::coingun_sync::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:window"}; coop::window_sync::Tick(); }  // base-window clean: deferred-apply retry (wipes go at the verb)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:window_draw_stream"}; coop::window_draw_stream::Tick(); }  // bay window: the host numbers and sends its draws, a client sends its own dabs and replays the host's
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:fridge_knock_sync"}; coop::fridge_knock_sync::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:skele_chair_sync"}; coop::skele_chair_sync::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:woodchipper_chip_sync"}; coop::woodchipper_chip_sync::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:craft_sync"}; coop::craft_sync::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:detector_sync"}; coop::detector_sync::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:bucket_pour"}; coop::bucket_pour::Tick(); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:grime"}; coop::grime_sync::Tick(); }  // surface grime: the lowering verbs' watches + the end-of-play subscription, until they take
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:bury"}; coop::bury_sync::Tick(); }  // the host's mounds: the receive boundary's window of refusals
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:movement_ledger"}; coop::movement_ledger::Tick(session); }  // HOST: throttled per-slot summary + the wire-vs-actor divergence sample (an ENGINE read, hence game thread)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:npc_host"}; coop::npc_sync::TickPoseStream(); }  // HOST: read NPCs -> publish EntityPose batch (host-only, no-op on client)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:npc_client"}; coop::npc_mirror::TickClientNpcs(); }  // CLIENT: apply batch + drive mirror interp (client-only, no-op on host)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:worldactor_host"}; coop::world_actor_sync::TickPoseStream(); }  // HOST: read event WorldActors -> publish WorldActorPose batch (host-only, no-op on client)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:worldactor_client"}; coop::world_actor_sync::TickClientWorldActors(); }  // CLIENT: apply batch + drive WorldActor mirror interp (client-only, no-op on host)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:octa_relay"}; coop::geom_octa_relay::Tick(); }  // CLIENT: the Octa's held Aggro and paired verdicts, replayed (a role test when idle)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:trash_clump_pose"}; coop::trash_clump_pose_stream::TickApplyAndDrive(session); }  // CLIENT: apply host-auth carry/flight pose batch + per-eid interp (client-only, no-op on host)
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::host_spawn_watcher::DrainPendingSpawns(&session); }  // adopt+express FinishSpawningActor Func-seam spawns (R-drop/place/Q-menu) one tick after Finish (key restored, hand actor excluded)
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::hand_give::HostTick(session); }  // HOST: a prop made for a guest's hand is told once the drain above named it
    // HOST: an ariral's requests, carried things and shoves, AFTER the drain above, which gives a dropped thing its id.
    // In this order: a thing an answered request hands over is recorded and claimed in the same tick.
    { PP::Scope _s{PP::Bucket::Interactable};
      ue_wrap::ScopedWalkTimer _w{"sync:follower"};
      coop::let_go_request::Tick(); coop::gun_thief_host::Tick();
      coop::creature_carry::Tick(); coop::creature_shove::Tick(); }
    if (isHost) { PP::Scope _s{PP::Bucket::Interactable}; coop::broom_push::Tick(); }  // HOST: stream the props and clumps a broom stroke pushed (AFTER the drain above, which names the trash that same stroke dispensed)
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_throw::Tick(); }  // the records of throws that waited out their grant (before the drain that reads them)
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_drop_intent::Tick(&session); }  // CLIENT: author a PropDropIntent for a detected place whose Key is parked (cheap no-op when empty / on host)
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::self_end::Tick(); }  // CLIENT: the contacts waiting for their copy's id are told the host
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::kerfur_form_assembler::Tick(); }  // GT FName-resolve the verbs + bind the containment seams (latches once; no-op after)
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::kerfur_command::Tick(); }  // menu commands; HOST: each sender's queued request, paced
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::remover_request::Tick(); }  // the init watch's settle; HOST: each sender's queued remover press, judged and paced
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::hit_intent::Tick(); }  // HOST: each sender's queued hit, judged and paced
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::props::container_act_host::Tick(); }  // HOST: each sender's queued container act, judged and paced; the holds' deadline
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_act_host::Tick(); }  // HOST: each sender's queued take or use, judged and paced
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::snack_act::Tick(&session); }  // HOST: the snacks marked this tick (a client's applied use, the host's own, a spill) published once each, after the judge above
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::props::container_act_request::Tick(); }  // the take watch's settle; CLIENT: the pending container act's wait bound and the commits to resend
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::props::pack_handover::Tick(); }  // CLIENT: a pack held in memory, filed or kept
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_act_request::Tick(); }  // the take-or-use watches' settle; CLIENT: the pending take or use's wait bound
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_act_erie::Tick(); }  // CLIENT: an unanswered feed gives its item back
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::kerfur_convert_host::Tick(); }  // HOST: each sender's queued kerfur conversion, paced
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_stick_sync::Tick(); }  // broadcast recorded stick commits NOW -- must precede local_streams' release edge (net_pump runs TickGameplay first)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:pause_guard"}; coop::pause_guard::Tick(isConnected); }  // coop no-pause invariant -- un-pause the world while connected (ESC menu stays usable; a paused peer froze its pose stream)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:run_end"}; coop::player::run_end_travel::Tick(); }  // the run-ending seam's session-scoped work: publish the seam's readiness (the verdict itself runs in the VM's body loop)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:save_cycle_off"}; coop::save_block::Tick(&session); }  // client native save-cycle OFF -- hold gamemode.disableSave=true (saveSlot_C::save gates gather+write on it); the SaveGameToSlot disk hook stays as the belt
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:sleep"}; coop::sleep_sync::Tick(); coop::nightmare_roll::Tick(); coop::level_visit::Tick(); }  // the local rest-state poll + its send + the client's dream hold and its own roll; a visit to another map
    // The host's wake events, its dreamer and the claims.
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:sleep_events"}; coop::sleep_events::Tick(session); }
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:sleep_rest"}; coop::sleep_rest::Tick(); }  // a rest (a client's, or the host's at 1): the effects' factor and food and coffee while it lasts
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:hunger_share"}; coop::hunger_share::Tick(); }  // the host's hunger rule: a write the player was not up for asked again
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:wisp_attack"}; coop::wisp_attack_sync::Tick(); }  // host: the wisp's pick, the close and the relay (host-only, no-op on client)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:wisp_tear"}; coop::wisp_tear_mirror::Tick(); }  // discharge the victim's scheduled ragdoll death (any peer, no-op until armed)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:player_inventory"}; coop::player_inventory_sync::Tick(); }  // the client's profile stream / the host's on-join push (+ the inventory_selftest=1 read-verify)
    { PP::Scope _s{PP::Bucket::Interactable}; coop::player_profile_stream::Tick(); }  // HOST: a hand-over's news a guest has not taken goes again
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:hotbar_icons"}; coop::hotbar_icon_edge::Tick(); }  // the game publishes its prop-icon tables AFTER its own post-load refresh of the quick-slot bar and tells only the equipment panel -- rebuild the bar once per world when they arrive
    coop::dev::dev_lanes::TickInventory(session);  // [dev] the live store readout and the pickup drill, each in its perf bucket
    if (isHost) { PP::Scope _s{PP::Bucket::TrashWatch};
      { coop::dev::clump_drill::CostScope _cost;  // [dev] the clump drill times the two calls below (a latched read when it is off)
      coop::trash_channel::TickCarry(session, coop::local_streams::LastHeldActor());  // birth-cert prune + land-settle commit + the close of a rested clump's lane
      coop::trash_roll::Tick(session, coop::players::Registry::Get().Local());  // open the clumps a broom stroke made or pushed + publish their roll (AFTER TickCarry so the latch is current; reads the local hand live)
      }
      coop::puppet_carry_drive::Tick(session); }  // drive each puppet-held clump to its hand + publish the host-auth carry/flight pose batch (AFTER TickCarry so the latch is current)
    if (isHost) { PP::Scope _s{PP::Bucket::Interactable}; coop::broom_stroke::Tick(session); }  // HOST: run the clients' queued broom strokes, one a tick a client (last: what a stroke spawns, sweeps and pushes is picked up next tick, as for the host's own)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:pack_trash"}; coop::pack_trash_intent::Tick(session); }  // client: spend the tools its presses sent; HOST: run one queued pack a tick a client
    { PP::Scope _s{PP::Bucket::Interactable}; coop::verb_lanes::Tick(session); }  // settle each verb lane's watches; HOST: run their queued intents
    { PP::Scope _s{PP::Bucket::Interactable}; coop::sleepingbag_sync::Tick(session); }  // settle the gates and serve bounded fold/unfold intents
    { PP::Scope _s{PP::Bucket::Interactable}; coop::kerfus_lanes::Tick(session); }  // the Kerfus lanes' watches; CLIENT: waiting states; HOST: queued verbs
    { PP::Scope _s{PP::Bucket::Interactable}; coop::served_player::Tick(); }  // HOST: the served robots' seams
    { PP::Scope _s{PP::Bucket::Interactable}; coop::flesh_rain_sync::Tick(); }  // HOST: a rain for a guest who came, came back or was left dry
    { PP::Scope _s{PP::Bucket::Interactable}; coop::murderfur_hunt::Tick(); }  // HOST: the ended murder kerfurs' hunts
    { PP::Scope _s{PP::Bucket::Interactable}; coop::spill_sync::Tick(); }  // the spills the hook saw
    { PP::Scope _s{PP::Bucket::Interactable}; coop::creature_show_host::Tick(); }  // HOST: creature states that did not go
    { PP::Scope _s{PP::Bucket::Interactable}; coop::ground_hose_sync::Tick(); }  // the hoses' drains, and the waiting states' poll
    { PP::Scope _s{PP::Bucket::Interactable}; coop::light_string_sync::Tick(); }  // the strings of lights: what was hung, what is owed
    coop::subsystems::world_events::Tick(session);  // events, trees, fixtures, spawner rolls, each with its perf scope
    { PP::Scope _s{PP::Bucket::TrashWatch};    coop::prop_tool_flags::Tick(); }  // the init watch's settle, once a second until it is live; HOST: each sender's queued properties-tool press, judged and paced; CLIENT: the states parked behind a hold
    { PP::Scope _s{PP::Bucket::Balance};       coop::balance_sync::Tick(); }  // host broadcasts once addPoints has run; client retries the pending mirror apply
    { PP::Scope _s{PP::Bucket::Balance};       ue_wrap::ScopedWalkTimer _w{"sync:upgrades"}; coop::upgrade_sync::Tick(session); }  // host polls the upgrade struct + broadcasts on change, and runs one queued purchase a tick a client; client retries the pending mirror
    coop::dev::dev_lanes::TickProbes(session, isConnected, isHost);  // [dev] the RE probes, each self-installing when its knob is set
}

}  // namespace coop::subsystems
