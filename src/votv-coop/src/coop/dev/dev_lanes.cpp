// coop/dev/dev_lanes.cpp -- see coop/dev/dev_lanes.h. The calls stand in the order the session's pump
// made them.

#include "coop/dev/dev_lanes.h"
#include "coop/dev/director/director.h"  // EndWalks: a drill's walks end with their session

#include "coop/dev/sleep_speedup_drill.h"  // [dev] whose sleep speeds the world up, one arm per value of the host's row
#include "coop/dev/atv_probe.h"
#include "coop/dev/away_drill.h"      // [dev] a player who is away says so, and the plates show it
#include "coop/dev/blackout_drill.h"  // [dev] a blackout on both peers, for the lanes' dev probe
#include "coop/dev/client_model_probe.h"  // kel-vs-scientist side-by-side visual check (ini client_model_probe=1)
#include "coop/dev/container_join_drill.h"  // [dev] an edit no world-ready peer could take reaches the joiner
#include "coop/dev/container_opener_probe.h"  // [dev] the actors far containers open through, on real objects
#include "coop/dev/container_writer_probe.h"  // [dev] a container writer the container lane never saw
#include "coop/dev/container_selftest.h"  // [dev] container-lane e2e circle (organic addLoot)
#include "coop/dev/container_view_drill.h"  // [dev] a container view closes as its opener leaves reach
#include "coop/dev/container_intent_drill.h"  // [dev] a client takes from a shared container by the player's click
#include "coop/dev/join_prop_loss_drill.h"  // [dev] a client's physics break and a position rekey at the join, measured on both peers
#include "coop/dev/pr64_drill.h"  // [dev] a client's E on a host-owned coin and a drive box's lid, measured on both peers
#include "coop/dev/container_route_census.h"  // [dev] each container verb counted by the route on its stack
#include "coop/dev/container_route_drill.h"  // [dev] the census drill: each route driven once on a client
#include "coop/dev/death_seam_census.h"  // [dev] every element end the death seam announces
#include "coop/dev/damage_probe.h"  // [dev] every player damage verb call, and by whom
#include "coop/dev/delivery_census_probe.h"  // COUNT the delivery-path actors
#include "coop/dev/desk_diag.h"  // [dev] desk/console divergence census
#include "coop/dev/door_drill.h"  // [dev] whether a remote player counts in a door's own sensor
#include "coop/dev/door_drill_dent.h"  // [dev] the door drill's dent arms
#include "coop/dev/drive_selftest.h"  // [dev] rack-lane e2e circles
#include "coop/dev/rack_birth_drill.h"  // [dev] a rack born holding rows reaches the client, which sends no op
#include "coop/dev/burn_revive_drill.h"  // [dev] a client who dies burning is revived with no fire
#include "coop/dev/clump_probe.h"  // [dev] a garbage clump's birth and launch
#include "coop/dev/clump_drill.h"  // [dev] the clump birth drill
#include "coop/dev/cremator_probe.h"  // [dev] the cremator's own burn on the local player
#include "coop/dev/drone_call_drill.h"  // [dev] a client's console press flies the host's drone
#include "coop/dev/dronesack_drill.h"  // [dev] a crate dropped onto the drone sack, both peers told
#include "coop/dev/atv_health_drill.h"  // [dev] the ATV lane's table judged on the ATV the host spawns (trap: the world's)
#include "coop/dev/atv_eject_drill.h"  // [dev] a wheel knocked off an ATV is the host's to express, never a client's
#include "coop/dev/seated_view_drill.h"  // [dev] a driver still sees the others' nameplates
#include "coop/dev/atv_part_drill.h"  // [dev] a client's unbolt and fit of an ATV's wheel, judged on both peers
#include "coop/dev/atv_spawn_drill.h"  // [dev] a runtime ATV reaches each client once
#include "coop/dev/throw_drill.h"  // [dev] a thrown container keeps its contents on the host
#include "coop/dev/garbage_rejoin_drill.h"  // [dev] a second join still cancels the garbage container's body
#include "coop/dev/fall_drill.h"  // [dev] a falling host birth lands on the client where it lands on the host
#include "coop/dev/remover_drill.h"  // [dev] the tool gun's remover pressed by a client
#include "coop/dev/prop_act_drill.h"  // [dev] a client's take or use of a shared prop asks the host first
#include "coop/dev/prop_tool_park_selftest.h"  // [dev] the order the tool's parked states replay in
#include "coop/dev/prop_syncer_drill.h"  // [dev] a client syncs a prop its own interaction moves: kick and forge, judged by the host and an observer
#include "coop/dev/sack_drill.h"  // [dev] a client's point sack is paid by the host, once
#include "coop/dev/equip_drill.h"  // [dev] every empty equipment slot takes an item, on either peer
#include "coop/dev/carried_drill.h"  // [dev] a guest's filled containers across a rejoin
#include "coop/dev/pack_probe.h"  // [dev] what putting on a backpack does on a live world
#include "coop/dev/pack_drill.h"  // [dev] the drill of the backpack hand-over
#include "coop/dev/carried_selftest.h"  // [dev] which of a container record's slots are carried
#include "coop/dev/flashlight_setup.h"  // [dev] the rig's flashlight held on
#include "coop/dev/hook_retrieve_drill.h"  // [dev] a client takes back an anchored hook, through the host
#include "coop/dev/nametag_drill.h"  // [dev] a prop's nametag is the host's, on every peer
#include "coop/dev/server_upgrade_drill.h"  // [dev] a client's install and take-out at a server box
#include "coop/dev/server_drill.h"  // [dev] a server box's break is the host's; a client's repair runs there
#include "coop/dev/camera_drill.h"  // [dev] a picked-up camera: does it stick to its wall again, and by whose hand
#include "coop/dev/sleepingbag_drill.h"  // [dev] a sleeping bag unrolls and folds on both peers, one for one
#include "coop/dev/notebook_drill.h"  // [dev] a notebook's page is written at one peer's editor and read on the others
#include "coop/dev/camera_state_drill.h"  // [dev] a security camera's two bits are the host's: the camera drill's acceptance arms
#include "coop/dev/sat_console_drill.h"  // [dev] a client's SAT console commands run on the host
#include "coop/dev/calib_drill.h"  // [dev] a dish's precision is the host's; a player's verb reaches it
#include "coop/dev/desk_crossing_drill.h"  // [dev] the desk's detection needle crosses on the host alone
#include "coop/dev/desk_ping_drill.h"      // [dev] a client's ping is rolled on the host
#include "coop/dev/desk_verb_drill.h"  // [dev] a client presses the desk's save family through its own input
#include "coop/dev/hotbar_icon_probe.h"
#include "coop/dev/load_reroll_watch.h"
#include "coop/dev/radio_tower_probe.h"
#include "coop/dev/drive_drill.h"  // [dev] a drive's row is the host's; a client's eraser press and births reach it
#include "coop/dev/download_drill.h"  // [dev] the download machine's arm and reset are the host's
#include "coop/dev/laptop_drill.h"  // [dev] the laptop's slot is the host's; a file edit lands on its own disc
#include "coop/dev/laptop_power_drill.h"  // [dev] the drill of the computer's power on two players
#include "coop/dev/laptop_power_measure.h"  // [dev] the computer's power chain read on both peers
#include "coop/dev/pc_parts_drill.h"  // [dev] the drill of the computer's loose parts on two players
#include "coop/dev/laptop_tab_drill.h"  // [dev] everyone sees the tab the PC's user is on, judged on the viewing peer
#include "coop/dev/explosion_drill.h"  // [dev] the explosion lane's drill: dissolve, apply, coast, malformed spawns
#include "coop/dev/octa_drill.h"  // [dev] the Geom Octa lane's drill: the host's births and the Octa's measured liveness
#include "coop/dev/fire_ignite_drill.h"  // [dev] a client's light on a salt rocket is performed by the host and flown
#include "coop/dev/cord_drill.h"  // [dev] cords plugged on both peers, judged by the host's word
#include "coop/dev/late_join_drill.h"  // [dev] the bind wait's tallies per kind, on a joiner once its join is idle
#include "coop/dev/cord_pos_drill.h"  // [dev] a corded maker that binds on a joiner keeps the floor while hidden
#include "coop/dev/coffee_drill.h"  // [dev] the coffee devices pressed on a client and the maker's state, judged by the host's word
#include "coop/dev/grid_drill.h"  // [dev] the power grid: a client's presses and repair, the host's break and lockout
#include "coop/dev/tower_drill.h"  // [dev] the coordinate towers: the host's break, a client's repair, a joiner's copy
#include "coop/dev/drone_probe.h"
#include "coop/dev/end_play_probe.h"  // [dev] every end of play against the K2_DestroyActor seam
#include "coop/dev/puppet_reg_probe.h"  // [dev] a remote player's puppet is registered at its begin-play
#include "coop/dev/pi0_selftest.h"  // [dev] a cleared Player Element keeps its id
#include "coop/dev/pi1_selftest.h"  // [dev] the scope mark, the call site, the const-reference hook and the caller's locals
#include "coop/dev/pi2_selftest.h"  // [dev] the call locals, the puppet-count listener, the puppet-body query
#include "coop/dev/pi3_drill.h"  // [dev] a creature spawned at a still peer's puppet is not served as this machine's player
#include "coop/dev/wisp_drill.h"  // [dev] the coloured wisps' drill
#include "coop/dev/births_drill.h"  // [dev] the creature births drill
#include "coop/dev/show_census.h"  // [dev] the census of what creatures show
#include "coop/dev/event_drill.h"  // [dev] the event lanes: a scheduler fire, a dev fire, the join snapshot
#include "coop/dev/command_drill.h"  // [dev] a typed command is run by the host and answered privately
#include "coop/dev/mv_drill.h"  // [dev] the /mv commands end to end against a seeded permission store
#include "coop/dev/stats_probe.h"  // [dev] every player stat read, written and restored in one frame, and the game's status effects added, listed and removed
#include "coop/dev/stat_order_drill.h"  // [dev] the host orders and queries a client's stats and effects and checks every answer
#include "coop/dev/chat_drill.h"  // [dev] the chat checks, judged in memory
#include "coop/dev/drill_chat.h"  // [dev] the drills' queued chat lines, paced to the host's talk rule
#include "coop/dev/mirror_sim_census.h"  // [dev] the guest's prop copies that do not simulate
#include "coop/net/net_clock.h"
#include "coop/dev/l10n_drill.h"  // [dev] the interface language, judged on each peer
#include "coop/dev/cheat_drill.h"  // [dev] the host's and the players' cheat tools, end to end
#include "coop/dev/ban_drill.h"  // [dev] the host bans a joined client by the moderation verb
#include "coop/dev/hint_row_probe.h"  // [dev] where each hint row stands and when its width was read
#include "coop/dev/message_places_drill.h"  // [dev] where the host's rules and the players' choices put the lines, three peers
#include "coop/dev/message_colours_drill.h"  // [dev] where each kind of line goes by default and its colour in the chat, two peers
#include "coop/dev/hand_copy_drill.h"  // [dev] the copies of an item in another player's hand stand, held, and are not saved
#include "coop/dev/shots_drill.h"  // [dev] a client's shot judged by the host and shown to a watcher, three peers
#include "coop/dev/bug_report_drill.h"  // [dev] a bug report is saved and its zip judged in memory
#include "coop/dev/grants_drill.h"  // [dev] this machine's local grants judged against an arm
#include "coop/dev/helper_drill.h"  // [dev] what a helper of the host may do to another, on three peers
#include "coop/dev/rights_drill.h"  // [dev] who may use the Sandbox menu and the cheats, on two peers
#include "coop/dev/engine_holes_drill.h"  // [dev] the holes the engine's behaviour leaves, judged on two peers
#include "coop/dev/spawn_menu_drill.h"  // [dev] the spawn menu's switch, strip and guest trim, on two peers
#include "coop/dev/world_cheats_drill.h"  // [dev] net.cheats, every door, on two and three peers
#include "coop/dev/pause_quit_drill.h"  // [dev] a peer quits through the pause menu's own button
#include "coop/dev/solo_trip_drill.h"  // [dev] a host alone takes the game's trips
#include "coop/dev/vidcam_hint_drill.h"  // [dev] a recording's start says how it stops, once
#include "coop/dev/pause_menu_probe.h"  // [dev] the pause menu's tree, its frame time and the cost of rows in it
#include "coop/dev/settings_drill.h"  // [dev] the host sets its own rows and the modules show they followed
#include "coop/dev/mannequin_drill.h"  // [dev] the walking mannequin's spawn and baseline drill
#include "coop/dev/fireext_drill.h"  // [dev] a wall-mounted fire extinguisher taken off and carried, watched on both peers
#include "coop/dev/body_push_drill.h"  // [dev] a client walks into a crate: the copies must rest alike
#include "coop/dev/setdown_drill.h"  // [dev] a prop a client sets down and stays against: how long its row stays open
#include "coop/dev/voice_engine_drill.h"  // [dev] voices played by the engine: heard in range, silent beyond it, recorded by the camcorder
#include "coop/dev/coast_drill.h"  // [dev] a crate a hand lets go of rests alike on both peers
#include "coop/dev/letgo_release_delay.h"  // [dev] the coast drill's held release
#include "coop/dev/constraint_join_drill.h"  // [dev] what a constraint ties to a driven prop gets a row and converges
#include "coop/dev/collision_probe.h"  // [dev] what collides with what on a pawn, as the engine reports it
#include "coop/dev/end_trace.h"  // [dev] what a copy does just after a drive End put it to sleep
#include "coop/dev/feedback_probe.h"  // [dev] every hint and 2D sound this peer makes, logged by role
#include "coop/dev/kerfur_seat_probe.h"  // [dev] which seat sees a kerfur radial command, logged by role
#include "coop/dev/atv_gate_drill.h"  // [dev] the ATV drill's rejoin hold
#include "coop/dev/requester_feedback_exercise.h"  // [dev] the requester feedback's hint, raised inside a scope for slot 1
#include "coop/dev/floppy_selftest.h"  // [dev] the disc-into-server media transfer, driven
#include "coop/dev/food_clock_probe.h"  // the food record's arrival catch-up and the two clocks behind it
#include "coop/dev/hand_drop_selftest.h"  // [dev] a prop through a hand and back out, driven
#include "coop/dev/hookdrag_selftest.h"  // [dev] a prop dragged by a hook, driven
#include "coop/dev/inventory_pickup_drill.h"  // dev drill: a client pockets three things and rejoins with them
#include "coop/dev/kerfur_convert_drill.h"  // [dev] a client turns a kerfur off and on beside a disc of its own
#include "coop/dev/kerfur_serve_drill.h"  // [dev] the host runs a client's Omega commands for that client
#include "coop/dev/kerfus_drill.h"  // [dev] a client turns the plain kerfur on and off through the host
#include "coop/dev/kerfus_throw_drill.h"  // [dev] the host throws the Kerfus; the client watches its copy
#include "coop/dev/kerfur_menu_drill.h"  // [dev] a kerfur turned on through its menu event, nested in a watched body
#include "coop/dev/keypad_drill.h"  // [dev] whether a client's typing lands on the host's verdict on both copies
#include "coop/dev/keypad_probe.h"
#include "coop/dev/lid_drill.h"  // [dev] the portable PC's lid, opened on the host and closed on the client
#include "coop/dev/subject_drill.h"  // [dev] a remote insert leaves the local player's grab alone
#include "coop/dev/light_drill.h"  // [dev] whether a client's switch press moves the host's group, and never its own
#include "coop/dev/light_group_census.h"
#include "coop/dev/lightswitch_probe.h"
#include "coop/dev/live_store_readout.h"  // READ-ONLY live personal store observability
#include "coop/dev/lookat_aim_drill.h"  // hold a peer's aim on a resting prop, so the churn probe has a reading
#include "coop/dev/lookat_churn_probe.h"  // how often the interaction UI's look-at set is rebuilt under a held aim
#include "coop/dev/meadow_selftest.h"  // [dev] a row into the host's signal database and out, the client's copy following
#include "coop/dev/midnight_drill.h"  // [dev] the host's midnight on demand, awake or inside the host's own sleep
#include "coop/dev/sleep_drill.h"  // [dev] a host's native sleep and a client's rest at the native rate, measured
#include "coop/dev/badsun_drill.h"  // [dev] a peer's own Bad Sun copy against its own clock, measured
#include "coop/dev/event_relay_drill.h"  // [dev] the host's creature event in a client's count, read through the relay
#include "coop/dev/creature_hit_drill.h"  // [dev] a parked creature's hit delivered to a client, a client's hit on it judged by the host
#include "coop/dev/hostile_drill.h"  // [dev] the receive boundary: a client forges malformed packets, the host judges
#include "coop/dev/native_pile_inert_probe.h"
#include "coop/dev/deskaudio_probe.h"   // [dev] the signal desk's sound components: spatial or not
#include "coop/dev/vent_probe.h"   // [dev] a crouched player's steps counted on the other peer
#include "coop/dev/dingus_drill.h"   // [dev] the dingus drill: a dingus found on one peer is found on every peer
#include "coop/dev/flood_drill.h"   // [dev] the basement flood is the host's on every peer: burst, mend, far, join
#include "coop/dev/pyramid_drill.h"   // [dev] the walking pyramid's brain is the host's and its gather reaches the client
#include "coop/dev/soltomia_drill.h"   // [dev] the garage Soltomia on every machine: show, join
#include "coop/dev/printer_drill.h"   // [dev] a 3D print is the host's job and every peer draws it: host-print, client-print, stand-in, join-mid
#include "coop/dev/printer_model_drill.h"  // [dev] a printer model the guest lacks crosses, shows and is refused when broken
#include "coop/dev/printer_model_forge.h"  // [dev] the host sends the guest six broken model files
#include "coop/dev/model_import_probe.h"  // [dev] probe: what the game's importer does with a printer model
#include "coop/dev/basedmove_drill.h"   // [dev] what a client riding the cargo lift does to the host's lift, measured
#include "coop/dev/kdress_drill.h"   // [dev] an Omega's outfit and its pat: put-on, take-off, pat, birth and join judged on both peers
#include "coop/dev/sound_drill.h"   // [dev] the sound relay's drill: a melee hit, the vent knock, and sounds the host must refuse
#include "coop/dev/blackfog_probe.h"   // [dev] the host rolls a black fog, logged on both
#include "coop/dev/object_index_probe.h"   // [dev] a second class listener beside the scan hub's, judged on both peers
#include "coop/dev/class_ready_drill.h"   // [dev] the host loads a class it asked class_ready to wait for, judged on the callback
#include "coop/dev/bury_drill.h"   // [dev] the host's mounds' drill: four arms and their reds
#include "coop/dev/bury_probe.h"   // [dev] the bury lane's measure probe: spawner, mounds, puppet overlap
#include "coop/dev/window_probe.h"   // [dev] the bay window's measure probe: dab order, every draw on rt_w
#include "coop/dev/window_drill.h"   // [dev] the bay window's draw stream: both targets compared pixel for pixel
#include "coop/dev/event_cue_drill.h"   // [dev] the host-only world events' drill: each event the EventCue lane shows a client
#include "coop/dev/puppet_gravgun_drill.h"   // [dev] a puppet's gravity gun component ticks nowhere but its owner's machine
#include "coop/dev/detector_drill.h"   // [dev] the metal detector lane: a client's checks reach the host, a forged far one does not
#include "coop/dev/vending_drill.h"   // [dev] a vending machine's coins, buys and stock are the host's
#include "coop/dev/cremator_fuel_drill.h"   // [dev] the cremator's fuel, valve and nozzle are the host's
#include "coop/dev/erie_drill.h"   // [dev] the living Erie is the host's
#include "coop/dev/state_events_drill.h"   // [dev] the balance, alarm and drive slots told by the game's events
#include "coop/dev/picture_drill.h"   // [dev] a custom picture's file name is the host's
#include "coop/dev/picture_drill_line.h"   // [dev] the picture download's line
#include "coop/dev/claims_drill.h"   // [dev] the claims base: a lane's claim, the host's end request and bound, the classes and the bucket
#include "coop/dev/holiday_drill.h"   // [dev] the world's holidays are the host's: a client's flags, a broom, an ATV
#include "coop/dev/prop_act_verb_drill.h"   // [dev] a treasure chest's and a bee box's verbs and state are the host's, on prop_act
#include "coop/dev/prop_act_fire_drill.h"   // [dev] fire is the host's and every peer shows it
#include "coop/dev/prop_health_drill.h"   // [dev] a prop's health crosses
#include "coop/dev/prop_tape_drill.h"   // [dev] the office tape's repair is the host's
#include "coop/dev/prop_act_port_drill.h"   // [dev] the families ported from the prop verb lane onto prop_act
#include "coop/dev/pd_measure.h"   // [dev] what a hit the host runs on its own prop yields, and what reaches a client
#include "coop/dev/add_component_probe.h"   // [dev] whether the native-function seam sees a gun's AddComponent
#include "coop/dev/opening_drill.h"   // [dev] a guest's opening of an order box and a burger is the host's
#include "coop/dev/native_spawn_probe.h"  // [dev] every allowlisted creature a Blueprint graph spawns here
#include "coop/dev/hand_record_drill.h"  // [dev] a held item's record on the other players' mirrors of that hand, judged by the host
#include "coop/dev/miner_drill.h"  // [dev] the mining rig drill: use, claim, record and join, judged by the host
#include "coop/dev/desk_dial_drill.h"  // [dev] the desk's polarity dial turned by the clients, judged by the host
#include "coop/dev/fieldmask_drill.h"  // [dev] a client's record intent against the fields a lane owns: camera, kerfus and drop
#include "coop/dev/order_probe.h"  // who writes the order queue, and what the drone delivers, per peer
#include "coop/dev/bind_wait_selftest.h"  // [dev] the bind wait's rules on stated inputs
#include "coop/dev/pile_late_load.h"   // [dev] the late-load seam: one save-loaded clump kept aside until its row defers
#include "coop/dev/pile_defer_drill.h"  // [dev] a joiner's real pile deferrals counted and their outcome checked, the host comparing poses
#include "coop/dev/pile_orphan_drill.h"  // [dev] a pile and a clump the host loses after the capture must be gone from the joiner after its sweep
#include "coop/dev/pile_take_drill.h"  // [dev] a take from a trash pile is the host's, its arms
#include "coop/dev/chipscrap_drill.h"  // [dev] a client scoops a trash pile with a shovel, the host judging the counts
#include "coop/dev/craft_drill.h"  // [dev] a client's craft at a workbench is the host's, its book told quietly
#include "coop/dev/content_measure.h"  // [dev] the whiteboard measure drill: the stroke facts a picture lane stands on
#include "coop/dev/content_proof.h"  // [dev] the whiteboard proof legs: board, claim, cross, claimjoin, handoff, cap, share, hostile
#include "coop/dev/order_selftest.h"  // exercise host-side order pricing end to end
#include "coop/dev/physmods_drill.h"  // [dev] a module plug and unplug are sent at their verbs, and a rejoin's load sends none
#include "coop/dev/host_settle_drill.h"  // [dev] a join in the host's start-up waits for it
#include "coop/dev/impact_damage_probe.h"  // [dev] what impactDamage receives, logged per call
#include "coop/dev/build_probe.h"  // [dev] the nail, wall and poster measured: damage routes, brick overlap
#include "coop/dev/build_state_probe.h"  // [dev] how a nail, a wall and a poster are born, changed and found
#include "coop/dev/build_identity_drill.h"  // [dev] the nail, wall and poster pieces carry keys the prop lane reads, across a rejoin
#include "coop/dev/building_join_drill.h"  // [dev] the host's walls and posters bound on a joiner, a lost one deleted by name
#include "coop/dev/wa_keep_drill.h"  // [dev] a host keeps its world actors when its last client leaves: the rejoiner is sent them
#include "coop/dev/host_keep_drill.h"  // [dev] a host keeps its owned state when its last client leaves: the rejoiner is told it as before
#include "coop/dev/building_state_drill.h"  // [dev] the host's walls and posters born, changed and removed on every client
#include "coop/dev/prop_birth_key_probe.h"  // the place/birth seam's key timing and drain exits
#include "coop/dev/oven_progress_drill.h"  // [dev] the oven's screws and lid raised on one screen, read on the other
#include "coop/dev/cookier_drill.h"  // [dev] the Cookier's walk on every machine
#include "coop/dev/possessor_drill.h"  // [dev] a client's kerfus possessor digs and possesses nothing
#include "coop/dev/screen_visit_drill.h"  // [dev] the main desk's visitors on every machine
#include "coop/dev/child_prop_drill.h"  // [dev] a bunkhouse door breaks on every machine
#include "coop/dev/pried_drill.h"  // [dev] a plank, a radiator and a security TV pried, judged from the host
#include "coop/dev/bulk_drill.h"  // [dev] the bulk transfer's rules, each judged at its event
#include "coop/dev/pry_drill.h"  // [dev] a stuck pryable pried off its wall, watched on both peers
#include "coop/dev/recycled_slot_drill.h"  // [dev] a recycled object slot, staged on the local pawn
#include "coop/dev/rng_roll_census.h"  // the dev roll census
#include "coop/dev/server_breaker_census.h"  // [dev] the server breaker's inputs, every 30 s
#include "coop/dev/rollover_watch.h"  // [dev] the day rollover: its verbs, the pulses' consumers, the day numbers and the hash digest
#include "coop/dev/roster_token_selftest.h"  // [dev] successor-ban drill (moderation token vs a recycled slot)
#include "coop/dev/run_and_wait_selftest.h"  // [dev] the one game-thread wait's five endings, provoked
#include "coop/dev/save_backups_selftest.h"  // [dev] the game's own backups listed under their main save, and an orphan on its own
#include "coop/dev/save_kit_selftest.h"  // [dev] a real save's preview read, imported as a texture, and a cut copy refused
#include "coop/dev/spawn_match_probe.h"  // the fuzzy-match candidate set and adoption watch
#include "coop/dev/store_table_probe.h"  // which mechanism can read a list_store row
#include "coop/dev/swinger_drill.h"  // [dev] what a dragged hinge door shows on the other peers
#include "coop/dev/toggle_drill.h"  // [dev] whether a toggle device's state crosses both ways
#include "coop/dev/world_first_check.h"  // [dev] client_world_first's verdict
#include "coop/dev/vitals_keepalive.h"  // [dev] autonomous long-exposure keepalive (ini vitals_keepalive_sec)
#include "coop/dev/strike_drill.h"  // [dev] a lightning strike is one for every player
#include "coop/dev/world_roll_drill.h"  // [dev] the day's world rolls: the host's crosses, a client's own is refused
#include "coop/dev/perf_probe.h"
#include "coop/dev/crowbarpry_drill.h"   // [dev] a client pries a board, its crowbar judged on the host
#include "coop/dev/clean_drill.h"  // [dev] the grime lane's clean and leaves drill arms
#include "coop/dev/bucket_drill.h"  // [dev] a bucket's water and a bag's units are the host's: each verb judged on both peers
#include "coop/dev/nameplate_drill.h"  // [dev] the native nameplate stands at the peer's head, judged on the host
#include "coop/dev/nameplate_probe.h"  // [dev] what a native nameplate costs a host once its client has joined
#include "coop/dev/skin_thumb_probe.h"  // [dev] what a picture of a skin, drawn from the skin on the preview mannequin, costs
#include "coop/dev/ragdoll_body_drill.h"  // [dev] how a viewer shows a fallen peer: rises, ends, recovers, joins, the receive caps
#include "coop/dev/connwords_drill.h"  // [dev] the connection words: the browser rows and pane, and the Players page's link words
#include "coop/net/session.h"

#include "ue_wrap/core/walk_timer.h"

namespace coop::dev::dev_lanes {

void Install(coop::net::Session& session) {
    coop::dev::mannequin_drill::Install();  // [dev] the walker's button in the Creatures tab (no-op unless mannequin_drill is set)
    coop::dev::engine_holes_drill::Install();  // [dev] the drill's marker door (no-op unless engine_holes_drill is on)
    coop::dev::rng_roll_census::Install(&session);  // [dev] driver/QuitGame interceptors (no-op unless rng_roll_census=1)
    coop::dev::server_breaker_census::Install(&session);  // [dev] the server breaker census (no-op unless server_breaker_census=1)
    coop::dev::desk_diag::Install(&session);  // [dev] desk divergence census: per-peer desk/comp/dish/coordLog snapshot (no-op unless desk_diag=1)
    coop::dev::rollover_watch::Install(&session);  // [dev] the day rollover instrument (no-op unless rollover_watch=1)
    coop::dev::midnight_drill::Install(&session);  // [dev] the midnight drill (no-op unless midnight_drill is set)
    coop::dev::sleep_drill::Install(&session);  // [dev] the sleep drill (no-op unless sleep_drill is set)
    coop::dev::badsun_drill::Install(&session);  // [dev] the Bad Sun drill (no-op unless badsun_drill is set)
    coop::dev::event_relay_drill::Install(&session);  // [dev] the creature event relay drill (no-op unless event_relay_drill is on)
    coop::dev::creature_hit_drill::Install(&session);  // [dev] the creature hit drill (no-op unless creature_hit_drill is set)
    coop::dev::hostile_drill::Install(&session);  // [dev] the receive-boundary drill (no-op unless hostile_drill is set)
    coop::dev::fire_ignite_drill::Install(&session);  // [dev] the salt rocket ignite drill (no-op unless fire_ignite_drill is set)
    coop::dev::cord_drill::Install(&session);  // [dev] the cord drill (no-op unless cord_drill is set)
    coop::dev::cord_pos_drill::Install(&session);  // [dev] the late-mirror drill (no-op unless cord_pos_drill is set)
    coop::dev::coffee_drill::Install(&session);  // [dev] the coffee drill (no-op unless coffee_drill is set)
    coop::dev::prop_act_drill::Install(&session);  // [dev] the act drill's phase says it is armed (no-op unless prop_act_drill is set)
    coop::dev::bulk_drill::Install(&session);  // [dev] the bulk drill's Dev stream types (no-op unless bulk_drill=1)
    coop::dev::world_roll_drill::Install(&session);  // [dev] the world roll drill (no-op unless world_roll_drill is set)
    coop::dev::strike_drill::Install(&session);  // [dev] the lightning strike drill (no-op unless strike_drill=on)
    coop::dev::kerfur_menu_drill::Install(&session);  // [dev] the kerfur menu drill (no-op unless kerfur_menu_drill=1)
    coop::dev::kerfur_convert_drill::Install(&session);  // [dev] the kerfur conversion drill (no-op unless kerfur_convert_drill=1)
    coop::dev::kerfus_drill::Install(&session);  // [dev] the Kerfus drill (no-op unless kerfus_drill=1)
    coop::dev::kerfus_throw_drill::Install(&session);  // [dev] the Kerfus throw drill (kerfus_throw_drill=1)
    coop::dev::kerfur_serve_drill::Install(&session);  // [dev] the Omega serve drill (kerfur_serve_drill=1)
    coop::dev::container_selftest::Install(&session);  // [dev] the container-lane e2e circle (no-op unless container_selftest=1)
    coop::dev::drive_selftest::Install(&session);  // [dev] rack-lane e2e circles (no-op unless drive_selftest=1)
    coop::dev::rack_birth_drill::Install(&session);  // [dev] the rack birth drill (no-op unless rack_birth_drill=1)
    coop::dev::burn_revive_drill::Install(&session);  // [dev] the burn revive drill (no-op unless burn_revive_drill=1)
    coop::dev::cremator_probe::Install(&session);  // [dev] the cremator probe (no-op unless cremator_probe=1)
    coop::dev::hand_drop_selftest::Install(&session);  // [dev] hand pickup+drop episodes (no-op unless hand_drop_selftest=1)
    coop::dev::floppy_selftest::Install(&session);  // [dev] disc/server insert+eject episodes (no-op unless floppy_selftest=1)
    coop::dev::hookdrag_selftest::Install(&session);  // [dev] a hook-dragged prop, both peers logging its position (no-op unless hookdrag_selftest=1)
    coop::dev::roster_token_selftest::Install(&session);  // [dev] successor-ban drill: a token captured from the previous occupant must be refused (no-op unless roster_token_selftest=1)
    coop::dev::pi3_drill::Install(&session);  // [dev] the PI-3 drill's observer (no-op unless pi3_drill is set)
    coop::dev::wisp_drill::Install(&session);  // [dev] the wisp drill's watches and quit hook (no-op unless wisp_drill is set)
    coop::dev::births_drill::Install(&session);  // [dev] the births drill marker (no-op unless births_drill is set)
    coop::dev::show_census::Install(&session);  // [dev] the creature shows' census hooks, on the host (no-op unless show_census is set)
    coop::dev::clump_probe::Install(&session);  // [dev] the clump birth probe (no-op unless clump_probe=1; its hook installs once)
    coop::dev::clump_drill::Install(session);  // [dev] the clump birth drill (no-op unless clump_drill is set)
    coop::dev::native_spawn_probe::Install(&session);  // [dev] the native-spawn record (no-op unless native_spawn_probe is set; installed once)
    coop::dev::impact_damage_probe::Install();  // [dev] the impactDamage watch (a latched read unless impact_damage_probe=1)
    coop::dev::opening_drill::Install();  // [dev] the opening drill's watches (a latched read unless opening_drill=1)
    coop::dev::feedback_probe::Install(&session);  // [dev] the hint watch and the 2D sound hook (a latched read unless feedback_probe=1)
    coop::dev::kerfur_seat_probe::Install(&session);  // [dev] the actionName and useSelectedAction watches (a latched read unless kerfur_seat_probe=1)
    coop::dev::atv_gate_drill::Install(&session);  // [dev] the rejoined client's held announce (a latched read unless atv_gate_drill is on in its second life)
    coop::dev::requester_feedback_exercise::Install(&session);  // [dev] the host's one hint inside slot 1's scope (a latched read unless requester_feedback_exercise=1)
    coop::dev::laptop_power_measure::Install(session);  // [dev] the computer's power chain measure (a latched read unless laptop_power_measure=1)
    coop::dev::laptop_power_drill::Install(session);  // [dev] the computer's power drill (no-op unless laptop_power_drill is set)
    coop::dev::printer_model_forge::Install();  // [dev] the broken model files (a latched read unless prn_forge=1)
    coop::dev::pc_parts_drill::Install(session);  // [dev] the loose parts' drill (no-op unless pc_parts_drill is set)
}

void EndSession() {
    // A drill's director walks end with their session: the pawn they drive outlives it.
    coop::director::EndWalks();
    // The two prop-seam probes print their run totals before the state they describe is cleared.
    coop::dev::prop_birth_key_probe::EmitVerdict();
    coop::dev::spawn_match_probe::EmitVerdict();
    coop::dev::food_clock_probe::OnDisconnect();  // [dev] tallies and the cached class, which a level change can unload
    coop::dev::lookat_churn_probe::OnDisconnect();  // [dev] the aim episodes, after the run's last reading
    coop::dev::rollover_watch::OnDisconnect();  // [dev] the per-world arm and the session's watch totals
    coop::dev::midnight_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::away_drill::OnDisconnect();  // [dev] INVALID if the session ended under it, its seams and window back
    coop::dev::sleep_drill::OnDisconnect();  // [dev] back to the first phase, the host's nightmare chance restored
    coop::dev::sleep_speedup_drill::OnDisconnect();  // [dev] back to the first phase, the host's nightmare chance restored
    coop::dev::badsun_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::event_relay_drill::OnDisconnect();  // [dev] the client's steps back to the first; the host keeps its krampus
    coop::dev::creature_hit_drill::OnDisconnect();  // [dev] the client's steps back to the first; the host keeps its creature
    coop::dev::hostile_drill::OnDisconnect();  // [dev] back to WaitArm; a rejoin re-arms
    coop::dev::world_roll_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::strike_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::kerfur_menu_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::kerfur_convert_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::kerfus_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::kerfus_throw_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::kerfur_serve_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::door_drill::OnDisconnect();  // [dev] the door list and readings belong to one world
    coop::dev::door_drill_dent::OnDisconnect();  // [dev] the dent arms' door and judging belong to one world
    coop::dev::toggle_drill::OnDisconnect();  // [dev] the device and its phase belong to one world
    coop::dev::swinger_drill::OnDisconnect();  // [dev] the lids, the walk and the counters belong to one world
    coop::dev::blackout_drill::OnDisconnect();  // [dev] the panel and the phase belong to one world
    coop::dev::light_drill::OnDisconnect();  // [dev] the switch, its group and the phase belong to one world
    coop::dev::keypad_drill::OnDisconnect();  // [dev] the keypad and the legs belong to one world
    coop::dev::container_view_drill::OnDisconnect();  // [dev] the ATV, the view and the walks belong to one world
    coop::dev::container_intent_drill::OnDisconnect();  // [dev] the target, the screen and the walk belong to one session
    coop::dev::join_prop_loss_drill::OnDisconnect();  // [dev] the cans, the pair and the steps belong to one session
    coop::dev::impact_damage_probe::OnDisconnect();  // [dev] the session's call count is said and cleared
    coop::dev::opening_drill::OnDisconnect();  // [dev] the drill's steps start over
    coop::dev::build_probe::OnDisconnect();  // [dev] the steps and the peers' marks start over; the world records stay
    coop::dev::build_state_probe::OnDisconnect();  // [dev] the steps and the peers' marks start over
    coop::dev::feedback_probe::OnDisconnect();  // [dev] the window's dropped count is said
    coop::dev::kerfur_seat_probe::OnDisconnect();  // [dev] the session's call counts are said and cleared
    coop::dev::requester_feedback_exercise::OnDisconnect();  // [dev] the once-latch clears
    coop::dev::pr64_drill::OnDisconnect();  // [dev] the arm's steps and its walk belong to one session
    coop::dev::container_route_drill::OnDisconnect();  // [dev] the fixtures and the steps belong to one session
    coop::dev::container_route_census::OnDisconnect();  // [dev] the census reports and starts over
    coop::dev::physmods_drill::OnDisconnect();  // [dev] the client arms again, so a rejoin says its line
    coop::dev::throw_drill::OnDisconnect();  // [dev] the backpack and its copy belong to one session
    coop::dev::garbage_rejoin_drill::OnDisconnect();  // [dev] the second join is what it judges
    coop::dev::atv_spawn_drill::OnDisconnect();  // [dev] the spawn belongs to one session
    coop::dev::atv_health_drill::OnDisconnect();  // [dev] the phases and the walk belong to one session
    coop::dev::atv_eject_drill::OnDisconnect();  // [dev] the phases and the walk belong to one session
    coop::dev::seated_view_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::atv_part_drill::OnDisconnect();  // [dev] back to the first step, the spawned ATV forgotten
    coop::dev::drill_chat::Reset();  // [dev] the queued lines and the talk budget belong to one session
    coop::dev::mirror_sim_census::OnDisconnect();  // [dev] an unended census says INVALID; the host's two props stay
    coop::dev::fall_drill::OnDisconnect();  // [dev] the drop belongs to one session
    coop::dev::remover_drill::OnDisconnect();  // [dev] the props and the toolgun belong to one session
    coop::dev::prop_act_drill::OnDisconnect();  // [dev] the steps, the target and the walk belong to one session
    coop::dev::prop_syncer_drill::OnDisconnect();  // [dev] the phases, the target and the walk belong to one session
    coop::dev::sack_drill::OnDisconnect();  // [dev] the sack and the counts belong to one session
    coop::dev::equip_drill::OnDisconnect();  // [dev] the drill's run belongs to one session
    coop::dev::carried_drill::OnDisconnect();  // [dev] the client's steps start over; the host's fixture stays for the rejoin
    coop::dev::pack_probe::OnDisconnect();  // [dev] the packs and the watch belong to one session
    coop::dev::pack_drill::OnDisconnect();  // [dev] the steps start over; a standing fixture stays for the rejoin
    coop::dev::hook_retrieve_drill::OnDisconnect();  // [dev] the cups and the hook belong to one session
    coop::dev::nametag_drill::OnDisconnect();  // [dev] the cup and the item belong to one session
    coop::dev::hand_record_drill::OnDisconnect();  // [dev] the steps and the marks belong to one session
    coop::dev::drone_call_drill::OnDisconnect();  // [dev] the console, the legs and the host's watch belong to one world
    coop::dev::dronesack_drill::OnDisconnect();  // [dev] the sack, the crate and the records belong to one session
    coop::dev::container_writer_probe::OnDisconnect();  // [dev] the readings belong to one world
    coop::dev::server_upgrade_drill::OnDisconnect();  // [dev] the box and the legs belong to one world
    coop::dev::server_drill::OnDisconnect();  // [dev] the same for the server break drill
    coop::dev::camera_drill::OnDisconnect();  // [dev] a rejoin's client walks to the camera again
    coop::dev::sleepingbag_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::notebook_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::camera_state_drill::OnDisconnect();  // [dev] a rejoin's client reads the camera again
    coop::dev::sat_console_drill::OnDisconnect();  // [dev] the steps and the host's counts belong to one session
    coop::dev::calib_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::drive_drill::OnDisconnect();  // [dev] the same for the drive drill
    coop::dev::late_join_drill::OnDisconnect();  // [dev] a rejoin's client prints its tallies again
    coop::dev::download_drill::OnDisconnect();  // [dev] the same for the download drill
    coop::dev::rack_birth_drill::OnDisconnect();  // [dev] a rejoin's peers run the drill again
    coop::dev::burn_revive_drill::OnDisconnect();  // [dev] a rejoin's client runs the drill again
    coop::dev::cremator_probe::OnDisconnect();  // [dev] a rejoin's client runs the probe again
    coop::dev::settings_drill::OnDisconnect();  // [dev] the steps start over
    coop::dev::mannequin_drill::OnDisconnect();  // [dev] the client's samples belong to one session
    coop::dev::laptop_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::laptop_power_measure::OnDisconnect();  // [dev] the steps, words and readings belong to one session
    coop::dev::laptop_power_drill::OnDisconnect();  // [dev] a client starts over; the host's run outlives the leaves it asks for
    coop::dev::pc_parts_drill::OnDisconnect();  // [dev] a client starts over; the host's run outlives the leave it asks for
    coop::dev::laptop_tab_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::explosion_drill::OnDisconnect();  // [dev] a rejoin's peers run their halves and arms again
    coop::dev::octa_drill::OnDisconnect();  // [dev] the arm's state back to its start, the guard put back
    coop::dev::fire_ignite_drill::OnDisconnect();  // [dev] a rejoin's peers run their steps again
    coop::dev::cord_drill::OnDisconnect();  // [dev] the client's steps start over; the host keeps its cast for a rejoin after its seven arms
    coop::dev::cord_pos_drill::OnDisconnect();  // [dev] both roles start over
    coop::dev::coffee_drill::OnDisconnect();  // [dev] the client's steps start over; the host keeps its cast for a rejoin after its five arms
    coop::dev::grid_drill::OnDisconnect();  // [dev] the panel and the legs belong to one world
    coop::dev::tower_drill::OnDisconnect();  // [dev] the tower and the legs belong to one world
    coop::dev::desk_verb_drill::OnDisconnect();  // [dev] the legs start over
    coop::dev::desk_crossing_drill::OnDisconnect();  // [dev] the legs start over, a held host step let go
    coop::dev::desk_ping_drill::OnDisconnect();  // [dev] the legs start over
    coop::dev::desk_dial_drill::OnDisconnect();  // [dev] the legs start over
    coop::dev::command_drill::OnDisconnect();  // [dev] the phases start over, the reply observer cleared
    coop::dev::mv_drill::OnDisconnect();  // [dev] the /mv script starts over, the reply observer cleared
    coop::dev::stats_probe::OnDisconnect();  // [dev] a rejoin's peers run the probe again
    coop::dev::stat_order_drill::OnDisconnect();  // [dev] the steps start over, an answer still in flight is ignored
    coop::dev::chat_drill::OnDisconnect();  // [dev] the drill starts over, a chat it opened is closed
    coop::dev::show_census::OnDisconnect();  // [dev] the census's closing table
    coop::dev::l10n_drill::OnDisconnect();  // [dev] the drill starts over, a menu it opened is closed
    coop::dev::cheat_drill::OnDisconnect();  // [dev] the drill starts over, a menu it opened is closed
    coop::dev::rights_drill::OnDisconnect();  // [dev] the drill starts over
    coop::dev::engine_holes_drill::OnDisconnect();  // [dev] a held key is let go; the host's run stands
    coop::dev::helper_drill::OnDisconnect();  // [dev] the script starts over
    coop::dev::spawn_menu_drill::OnDisconnect();  // [dev] the drill starts over
    coop::dev::world_cheats_drill::OnDisconnect();  // [dev] the drill starts over, what it set is put back
    coop::dev::ban_drill::OnSessionEnd();  // [dev] empty by design: its one state, the step, stands
    coop::dev::message_colours_drill::OnSessionEnd();  // [dev] an unended run says INVALID and puts its rows back
    coop::dev::message_places_drill::OnSessionEnd();  // [dev] an unended run says INVALID and puts its rows back
    coop::dev::hint_row_probe::OnSessionEnd();  // [dev] the watched rows are summed up and the totals said
    coop::dev::shots_drill::OnDisconnect();  // [dev] the steps and the guards start over
    coop::dev::bury_drill::OnDisconnect();  // [dev] the arm starts over for a rejoin's peers
    coop::dev::pause_quit_drill::OnDisconnect();  // [dev] a pending wait for the pause menu is dropped; the per-process latch stands
    coop::dev::solo_trip_drill::OnSessionStop();  // [dev] what stood when the session stopped
    coop::dev::vidcam_hint_drill::OnDisconnect();  // [dev] a wait in progress is dropped; the per-process latch stands
    coop::dev::pause_menu_probe::OnDisconnect();  // [dev] a probe in flight ends with its session
    coop::dev::order_selftest::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::bind_wait_selftest::OnDisconnect();  // [dev] a rejoin's client runs the checks again
    coop::dev::pile_late_load::OnDisconnect();  // [dev] a clump still aside goes back to its saved pose
    coop::dev::pile_defer_drill::OnDisconnect();  // [dev] a rejoin's client counts and reports again
    coop::dev::pile_orphan_drill::OnDisconnect();  // [dev] a rejoin's client reads and judges again
    coop::dev::chipscrap_drill::OnDisconnect();  // [dev] the walk is cancelled; a host that passed waits for the joiner
    coop::dev::craft_drill::OnDisconnect();  // [dev] the client's walk is cancelled and its run judged afresh; a host that made the craft keeps it for the joiner
    coop::dev::vending_drill::OnDisconnect();  // [dev] the client's walk is cancelled and its run judged afresh; a host that finished its legs keeps the machine for the joiner
    coop::dev::window_drill::OnDisconnect();  // [dev] the bay window drill is judged afresh in the next life
    coop::dev::cremator_fuel_drill::OnDisconnect();  // [dev] the client's walk is cancelled and its run judged afresh; a host that finished its legs keeps the machine for the joiner
    coop::dev::erie_drill::OnDisconnect();  // [dev] the Erie drill's walk cancelled
    coop::dev::picture_drill::OnDisconnect();  // [dev] the client's walk is cancelled; the host's end and an INVALID (the client left mid-arm) run here too
    coop::dev::picture_drill_line::OnDisconnect();
    coop::dev::claims_drill::OnDisconnect();  // [dev] the client's walk is cancelled and the drill starts afresh
    coop::dev::content_proof::OnDisconnect();  // [dev] the content drill starts afresh for the next session
    coop::dev::holiday_drill::OnDisconnect();  // [dev] the drill starts afresh for the next session
    coop::dev::prop_act_verb_drill::OnDisconnect();  // [dev] the walks are cancelled and the steps start over; a host that finished its legs keeps the props for a joiner
    coop::dev::prop_act_fire_drill::OnDisconnect();  // [dev] the fire drill's steps start over; a host that lit a fire for a joiner keeps it
    coop::dev::prop_health_drill::OnDisconnect();  // [dev] the health drill's steps start over; a host that damaged a box for a joiner keeps it
    coop::dev::prop_tape_drill::OnDisconnect();  // [dev] the tape drill's steps start over
    coop::dev::prop_act_port_drill::OnDisconnect();  // [dev] the ported families' drill: its walks cancelled, its steps start over
    coop::dev::pile_take_drill::OnDisconnect();  // [dev] both sides start over
    coop::dev::pd_measure::OnDisconnect();  // [dev] the steps and the words start over
    coop::dev::meadow_selftest::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::lid_drill::OnDisconnect();  // [dev] the PC and the legs belong to one world
    coop::dev::subject_drill::OnDisconnect();  // [dev] the drives and the legs belong to one world
    coop::dev::lookat_aim_drill::OnDisconnect();  // [dev] the held target, which the next world does not have
    coop::dev::fireext_drill::OnDisconnect();  // [dev] back to the first step, the watch emptied
    coop::dev::dingus_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::flood_drill::OnDisconnect();  // [dev] back to the first step (the join arm's burst stands)
    coop::dev::pyramid_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::soltomia_drill::OnDisconnect();  // [dev] back to the first step (the join arm remembers its first life)
    coop::dev::printer_drill::OnDisconnect();  // [dev] back to the first step (the join arm remembers its first life)
    coop::dev::printer_model_drill::OnDisconnect();  // [dev] its files removed; a host whose guest left goes on alone
    coop::dev::model_import_probe::OnDisconnect();  // [dev] its files removed, the probe over
    coop::dev::kdress_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::bucket_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::ragdoll_body_drill::OnDisconnect();  // [dev] back to the first step, the auto get-up given back
    coop::dev::miner_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::fieldmask_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::body_push_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::setdown_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::voice_engine_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::coast_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::letgo_release_delay::OnDisconnect();  // [dev] a held release dies with its session
    coop::dev::constraint_join_drill::OnDisconnect();  // [dev] a rejoin runs the drill again (a c2 host keeps its set)
    coop::dev::vent_probe::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::deskaudio_probe::OnDisconnect();  // [dev] a rejoin judges the desk again
    coop::dev::pry_drill::OnDisconnect();  // [dev] back to the first step, the watch emptied
    coop::dev::crowbarpry_drill::OnDisconnect();  // [dev] the host's board is destroyed, both halves start over
    coop::dev::oven_progress_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::cookier_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::possessor_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::screen_visit_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::child_prop_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::pried_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::bulk_drill::OnDisconnect();  // [dev] the host keeps its place (the client leaving is a leg); a client's drill ends with its process
    coop::dev::pi3_drill::OnDisconnect();  // [dev] a spawner mid-arm is abandoned, a still peer lets go
    coop::dev::clump_probe::OnDisconnect();  // [dev] the totals are said and the probed sets cleared
    coop::dev::clump_drill::OnDisconnect();  // [dev] the client's records and the host's latch
    coop::dev::native_spawn_probe::OnDisconnect();  // [dev] the per-source counts are said and the records cleared
    coop::dev::floppy_selftest::EmitVerdict();  // [dev] which disc episodes fired, and which never did
    coop::dev::hookdrag_selftest::EmitVerdict();  // [dev] how far the dragged prop moved here
    coop::dev::hand_drop_selftest::EmitVerdict();  // [dev] which hand episodes fired, and what each peer counted
}

void RearmSelftests() {
    coop::dev::container_selftest::OnDisconnect();  // [dev] re-arm the circle on reconnect
    coop::dev::container_join_drill::OnDisconnect();  // [dev] a later session's joiners start over
    coop::dev::floppy_selftest::OnDisconnect();  // [dev] re-arm the disc episodes on reconnect
    coop::dev::hookdrag_selftest::OnDisconnect();  // [dev] re-arm the drag on reconnect
    coop::dev::hand_drop_selftest::OnDisconnect();  // [dev] re-arm the hand episodes on reconnect
}

void TickLoadWindow(coop::net::Session& session) {
    coop::dev::hotbar_icon_probe::Tick();  // [dev] the quick-slot bar's icons, decided during the load
    coop::dev::load_reroll_watch::Tick(session);  // [dev] what it watches runs inside the world load
    coop::dev::radio_tower_probe::Tick(session);  // [dev] the radio tower's state and calls (one string read when off)
    coop::dev::desk_verb_drill::TickLoad(&session);  // [dev] the join's census, armed ahead of the load it counts
    coop::dev::explosion_drill::TickLoad(&session);  // [dev] the explosion drill's load half, inside the world load
    coop::dev::join_prop_loss_drill::TickLoad(&session);  // [dev] the join prop-loss drill's destroy ahead of the bracket (a latched enum read when off)
}

void TickDrills(coop::net::Session& session) {
    coop::dev::drill_chat::Pump(coop::net::NowMs());  // [dev] the drills' queued chat lines, one per the host's talk pace (an empty-queue check when idle)
    coop::dev::mirror_sim_census::Tick(session);  // [dev] the client's two counts, the host's two props (a latched read when off)
    coop::dev::flashlight_setup::Tick();  // [dev] the rig flashlight's slow charge top-up (a latched enum read when off)
    coop::dev::rng_roll_census::Tick();  // [dev] the roll censuses (a single bool read when off)
    coop::dev::server_breaker_census::Tick();  // [dev] the server breaker census (a single bool read when off)
    coop::dev::desk_diag::Tick();  // [dev] desk divergence census (single bool read when off; self-throttled)
    coop::dev::rollover_watch::Tick();  // [dev] the day rollover (a single bool read when off)
    coop::dev::midnight_drill::Tick();  // [dev] the midnight drill's phases (a single enum read when off)
    coop::dev::sleep_drill::Tick();  // [dev] the sleep drill's phases (a single enum read when off)
    coop::dev::badsun_drill::Tick();  // [dev] the Bad Sun drill's phases (a single enum read when off)
    coop::dev::event_relay_drill::Tick();  // [dev] the creature event relay drill's steps (a single bool read when off)
    coop::dev::creature_hit_drill::Tick();  // [dev] the creature hit drill's steps (a single enum read when off)
    coop::dev::hostile_drill::Tick();  // [dev] the receive-boundary drill's arm/judge (a single enum read when off)
    coop::dev::world_roll_drill::Tick();  // [dev] the world roll drill's arms (a single enum read when off)
    coop::dev::strike_drill::Tick();  // [dev] the lightning strike drill (one config read when off)
    coop::dev::kerfur_menu_drill::Tick();  // [dev] the kerfur menu drill's phases (a single bool read when off)
    coop::dev::kerfur_convert_drill::Tick();  // [dev] the kerfur conversion drill's phases (a single bool read when off)
    coop::dev::kerfus_drill::Tick();  // [dev] the Kerfus drill's phases (a single bool read when off)
    coop::dev::kerfus_throw_drill::Tick();  // [dev] the Kerfus throw drill's phases (a single bool read when off)
    coop::dev::kerfur_serve_drill::Tick();  // [dev] the Omega serve drill's phases (a single bool read when off)
    coop::dev::prop_birth_key_probe::Tick();  // [dev] periodic seam totals (a single bool read when off)
    coop::dev::host_settle_drill::Tick(session);  // [dev] the host settle drill's verdict (a single bool read when off)
    coop::dev::food_clock_probe::Tick();  // [dev] the food catch-up's clock reading (a single bool read when off)
    coop::dev::lookat_churn_probe::Tick();  // [dev] the interaction UI's rebuild rate under a held aim (a single bool read when off)
    coop::dev::desk_dial_drill::Tick(&session);  // [dev] the desk's dial drill (a latched read when off)
    coop::dev::lookat_aim_drill::Tick(&session);  // [dev] walk to a prop and hold the aim (a single bool read when off)
    coop::dev::door_drill::Tick(&session);  // [dev] the door drill's sensor readings and walk (a single bool read when off)
    coop::dev::door_drill_dent::Tick(&session);  // [dev] the door drill's dent arms (a latched enum read when off)
    coop::dev::event_drill::Tick(&session);  // [dev] the event drill's fires and count (a single bool read when off)
    coop::dev::settings_drill::Tick(&session);  // [dev] the settings drill's steps (a latched enum compare when off)
    coop::dev::mannequin_drill::Tick(&session);  // [dev] the mannequin drill's phases (a single enum read when off)
    coop::dev::toggle_drill::Tick(&session);  // [dev] the toggle drill's toggles (a single check when off)
    coop::dev::swinger_drill::Tick(&session);  // [dev] the swinger drill's watch and drag (a single check when off)
    coop::dev::world_first_check::Tick();  // [dev] client_world_first's verdict (a single bool read when off)
    coop::dev::blackout_drill::Tick(&session);  // [dev] the blackout drill's fire and reads (a single bool read when off)
    coop::dev::lid_drill::Tick(&session);  // [dev] the lid drill's legs (a single bool read when off)
    coop::dev::subject_drill::Tick(&session);  // [dev] the subject drill's legs (a single enum read when off)
    coop::dev::light_drill::Tick(&session);  // [dev] the light drill's presses (a single bool read when off)
    coop::dev::keypad_drill::Tick(&session);  // [dev] the keypad drill's legs (a single bool read when off)
    coop::dev::fireext_drill::Tick(&session);  // [dev] the fire extinguisher drill (a single bool read when off)
    coop::dev::body_push_drill::Tick(&session);  // [dev] the body-push drill (a latched bool read when off)
    coop::dev::setdown_drill::Tick(&session);  // [dev] the set-down drill (a latched bool read when off)
    coop::dev::voice_engine_drill::Tick(&session);  // [dev] the voice engine drill (a latched enum read when off)
    coop::dev::coast_drill::Tick(&session);  // [dev] the coast drill (a latched enum read when off)
    coop::dev::letgo_release_delay::Tick();  // [dev] the client's held releases (an empty-queue check when off)
    coop::dev::constraint_join_drill::Tick(&session);  // [dev] the constraint-join drill (a latched enum read when off)
    coop::dev::collision_probe::Tick();  // [dev] the pawns' collision, logged (a latched bool read when off)
    coop::dev::end_trace::Tick();  // [dev] the copies an End slept, traced (a latched bool read when off)
    coop::dev::pry_drill::Tick(&session);  // [dev] the pry drill (a single read when off)
    coop::dev::oven_progress_drill::Tick(&session);  // [dev] the oven screen drill (a single read when off)
    coop::dev::cookier_drill::Tick(&session);  // [dev] the Cookier drill (a latched read when off)
    coop::dev::possessor_drill::Tick(&session);  // [dev] the possessor drill (a single read when off)
    coop::dev::screen_visit_drill::Tick(&session);  // [dev] the visitors drill (a latched read when off)
    coop::dev::child_prop_drill::Tick(&session);  // [dev] the bunkhouse door drill (a latched read when off)
    coop::dev::pried_drill::Tick(&session);  // [dev] the pried-prop drill (a single read when off)
    coop::dev::bulk_drill::Tick(&session);  // [dev] the bulk transfer drill (a latched bool read when off)
    coop::dev::recycled_slot_drill::Tick();  // [dev] the recycled-slot drill (a single read when off)
    coop::dev::spawn_match_probe::Tick();  // [dev] periodic fuzzy-match totals (a single bool read when off)
    coop::dev::container_selftest::Tick();  // [dev] the container-lane e2e circle (a single bool read when off)
    coop::dev::container_join_drill::Tick(&session);  // [dev] the container join drill (a single bool read when off)
    coop::dev::container_opener_probe::Tick(&session);  // [dev] far containers' openers and the reach to them (latched read when off)
    coop::dev::container_writer_probe::Tick(&session);  // [dev] a container changed by a writer nothing watches (latched read when off)
    coop::dev::container_view_drill::Tick(&session);  // [dev] the view-close drill (a single bool read when off)
    coop::dev::container_intent_drill::Tick(&session);  // [dev] the container intent drill (a latched bool read when off)
    coop::dev::join_prop_loss_drill::Tick(&session);  // [dev] the join prop-loss drill (a latched enum read when off)
    coop::dev::pr64_drill::Tick(&session);  // [dev] the pr64 drill (a latched enum read when off)
    coop::dev::container_route_census::Tick(&session);  // [dev] the route census (a latched string read when off)
    coop::dev::container_route_drill::Tick(&session);  // [dev] the census drill (a latched bool read when off)
    coop::dev::physmods_drill::Tick(&session);  // [dev] the module-plug drill (a single bool read when off)
    coop::dev::throw_drill::Tick(&session);  // [dev] the throw drill (latched string compares when off)
    coop::dev::garbage_rejoin_drill::Tick(&session);  // [dev] the garbage rejoin drill (a latched bool read when off)
    coop::dev::atv_spawn_drill::Tick(&session);  // [dev] the ATV spawn drill (latched string compares when off)
    coop::dev::atv_health_drill::Tick(&session);  // [dev] the ATV health drill (a latched enum read when off)
    coop::dev::atv_eject_drill::Tick(&session);  // [dev] the ATV eject drill (a latched enum read when off)
    coop::dev::seated_view_drill::Tick(&session);  // [dev] the nameplates from an ATV's seat (a latched read when off)
    coop::dev::atv_part_drill::Tick(&session);  // [dev] the ATV part drill (a latched enum read when off)
    coop::dev::fall_drill::Tick(&session);  // [dev] the fall drill (a latched bool read when off)
    coop::dev::remover_drill::Tick(&session);  // [dev] the remover drill (a latched enum read when off)
    coop::dev::prop_act_drill::Tick(&session);  // [dev] the act drill (one bool read when off)
    coop::dev::prop_syncer_drill::Tick(&session);  // [dev] the prop syncer drill (a latched enum read when off)
    coop::dev::sack_drill::Tick(&session);  // [dev] the point sack drill (a latched bool read when off)
    coop::dev::equip_drill::Tick(&session);  // [dev] the equipment drill (a latched read when off)
    coop::dev::carried_drill::Tick(&session);  // [dev] the carried drill (a latched read when off)
    coop::dev::pack_probe::Tick(&session);  // [dev] the backpack measurements (a latched read when off)
    coop::dev::pack_drill::Tick(&session);  // [dev] the hand-over drill (a latched read when off)
    coop::dev::carried_selftest::Tick(&session);  // [dev] the carried contents' engine rows (a latched read when off)
    coop::dev::hook_retrieve_drill::Tick(&session);  // [dev] the hook retrieve drill (a latched bool read when off)
    coop::dev::nametag_drill::Tick(&session);  // [dev] the nametag drill (a latched read when off)
    coop::dev::drone_call_drill::Tick(&session);  // [dev] the drone console drill (a single bool read when off)
    coop::dev::dronesack_drill::Tick(&session);  // [dev] the drone sack drill (a single bool read when off)
    coop::dev::server_upgrade_drill::Tick(&session);  // [dev] the server upgrade drill (a single bool read when off)
    coop::dev::server_drill::Tick(&session);  // [dev] the server break drill (two short string compares when off)
    coop::dev::camera_drill::Tick(&session);  // [dev] the camera re-stick drill (a latched bool read when off)
    coop::dev::sleepingbag_drill::Tick(&session);  // [dev] the sleeping-bag drill (a latched string compare when off)
    coop::dev::notebook_drill::Tick(&session);  // [dev] the notebook drill (a latched string compare when off)
    coop::dev::camera_state_drill::Tick(&session);  // [dev] the camera state arms (a latched string compare when off)
    coop::dev::sat_console_drill::Tick(&session);  // [dev] the SAT console drill (two short string compares when off)
    coop::dev::calib_drill::Tick(&session);  // [dev] the precision drill (two short string compares when off)
    coop::dev::drive_drill::Tick(&session);  // [dev] the drive drill (two short string compares when off)
    coop::dev::late_join_drill::Tick(&session);  // [dev] the bind wait's tallies (a latched bool read when off)
    coop::dev::pile_late_load::Tick();  // [dev] the late-load seam (a cached bool read when off)
    coop::dev::pile_defer_drill::Tick(&session);  // [dev] the pile deferral drill (a latched enum read when off)
    coop::dev::chipscrap_drill::Tick(&session);  // [dev] the chip pile scoop drill (a latched enum read when off)
    coop::dev::craft_drill::Tick(&session);  // [dev] the workbench craft drill (a latched enum read when off)
    coop::dev::content_measure::Tick(&session);  // [dev] the whiteboard measure drill (a latched enum read when off)
    coop::dev::content_proof::Tick(&session);  // [dev] the whiteboard proof legs (a latched enum read when off)
    coop::dev::download_drill::Tick(&session);  // [dev] the download drill (two short string compares when off)
    coop::dev::laptop_drill::Tick(&session);  // [dev] the laptop drill (a latched read when off)
    coop::dev::laptop_power_measure::Tick(&session);  // [dev] the power chain measure (a bool read when off)
    coop::dev::laptop_power_drill::Tick(&session);  // [dev] the power drill (a bool read when off)
    coop::dev::pc_parts_drill::Tick(&session);  // [dev] the loose parts' drill (a latched enum read when off)
    coop::dev::laptop_tab_drill::Tick(&session);  // [dev] the PC tab drill (a latched string compare when off)
    coop::dev::explosion_drill::Tick(&session);  // [dev] the explosion lane's drill: dissolve's world half, the other arms' ticks (a latched string compare when off)
    coop::dev::octa_drill::Tick(&session);  // [dev] the Geom Octa drill (a latched string compare when off)
    coop::dev::fire_ignite_drill::Tick();  // [dev] the salt rocket ignite drill (a latched enum read when off)
    coop::dev::cord_drill::Tick();  // [dev] the cord drill (a latched read when off)
    coop::dev::cord_pos_drill::Tick();  // [dev] the late-mirror drill (a latched read when off)
    coop::dev::coffee_drill::Tick();  // [dev] the coffee drill (a latched read when off)
    coop::dev::grid_drill::Tick(&session);  // [dev] the power grid drill (a latched read when off)
    coop::dev::tower_drill::Tick(&session);  // [dev] the coordinate towers drill (a latched read when off)
    coop::dev::desk_verb_drill::Tick(&session);  // [dev] the desk's save family drill (a latched read when off)
    coop::dev::desk_crossing_drill::Tick(&session);  // [dev] the needle's crossing drill (a latched read when off)
    coop::dev::desk_ping_drill::Tick(&session);  // [dev] the ping verdict drill (a latched read when off)
    coop::dev::command_drill::Tick(&session);  // [dev] the commands drill (a latched read when off)
    coop::dev::mv_drill::Tick(&session);  // [dev] the /mv drill (a latched read when off)
    coop::dev::stats_probe::Tick(&session);  // [dev] the player stats and status effects probe (a latched read when off)
    coop::dev::stat_order_drill::Tick(&session);  // [dev] the stat order drill's steps (a latched read when off)
    coop::dev::chat_drill::Tick(&session);  // [dev] the chat drill (a latched read when off)
    coop::dev::show_census::Tick(&session);  // [dev] the census's class lists and keep-alive (a latched read when off)
    coop::dev::l10n_drill::Tick(&session);  // [dev] the l10n drill (a latched read when off)
    coop::dev::cheat_drill::Tick(&session);  // [dev] the cheat tools drill (a latched read when off)
    coop::dev::rights_drill::Tick(&session);  // [dev] the rights drill (a latched read when off)
    coop::dev::engine_holes_drill::Tick(&session);  // [dev] the engine holes drill (a latched read when off)
    coop::dev::helper_drill::Tick(&session);  // [dev] the helper drill (a latched read when off)
    coop::dev::spawn_menu_drill::Tick(&session);  // [dev] the spawn menu drill (a latched read when off)
    coop::dev::ban_drill::Tick(&session);  // [dev] the host ban drill (a latched read when off)
    coop::dev::message_colours_drill::Tick(&session);  // [dev] the message colours drill (a latched read when off)
    coop::dev::message_places_drill::Tick(&session);  // [dev] the message places drill (a latched read when off)
    coop::dev::hand_copy_drill::Tick(&session);  // [dev] the hand copy drill (a latched read when off)
    coop::dev::shots_drill::Tick(&session);  // [dev] the shots drill (a latched string compare when off)
    coop::dev::bug_report_drill::Tick(&session);  // [dev] the bug-report drill (a latched read when off)
    coop::dev::grants_drill::Tick(&session);  // [dev] the local grants drill (a latched read when off)
    coop::dev::pause_quit_drill::Tick(&session);  // [dev] the pause-quit drill (a latched read when off)
    coop::dev::vidcam_hint_drill::Tick(&session);  // [dev] the video camera hint drill (a latched read when off)
    coop::dev::pause_menu_probe::Tick(&session);  // [dev] the pause-menu probe (a latched read when off)
    coop::dev::crowbarpry_drill::Tick(&session);  // [dev] the crowbar pry drill (a latched read when off)
    coop::dev::clean_drill::Tick(&session);  // [dev] the grime lane's clean and leaves arms (a latched enum read when off)
    coop::dev::bucket_drill::Tick(&session);  // [dev] the bucket drill (a latched enum read when off)
    coop::dev::ragdoll_body_drill::Tick(&session);  // [dev] the fallen peer's drill (a latched enum read when off)
    coop::dev::connwords_drill::TickList();  // [dev] the Players page's link words, judged on the host (a latched enum read when off)
    coop::dev::drive_selftest::Tick();  // [dev] rack-lane e2e circles (single bool read when off; 5 s self-throttle)
    coop::dev::rack_birth_drill::Tick();  // [dev] the rack birth drill (a latched read when off)
    coop::dev::burn_revive_drill::Tick();  // [dev] the burn revive drill (a latched read when off)
    coop::dev::cremator_probe::Tick();  // [dev] the cremator probe (a latched read when off)
    coop::dev::floppy_selftest::Tick();  // [dev] disc/server episodes (single bool read when off; 6 s census period)
    coop::dev::hookdrag_selftest::Tick();  // [dev] the hook drag and its 4 Hz position log (single bool read when off)
    coop::dev::hand_drop_selftest::Tick();  // [dev] hand pickup+drop episodes (single bool read when off)
    coop::dev::run_and_wait_selftest::Tick();  // [dev] the wait's endings, once (single latched read when off)
    coop::dev::end_play_probe::Tick();  // [dev] the end-of-play seam against the K2 seam (single latched read when off)
    coop::dev::puppet_reg_probe::Tick();  // [dev] each puppet judged at its begin-play and end of play (latched read when off)
    coop::dev::pi0_selftest::Tick(&session);  // [dev] a cleared Player Element keeps its id, once (latched read when off)
    coop::dev::pi1_selftest::Tick(&session);  // [dev] the substrate primitives' selftest, once (latched read when off)
    coop::dev::pi2_selftest::Tick(&session);  // [dev] the puppet-identity substrate's selftest, once (latched read when off)
    coop::dev::save_kit_selftest::Tick(&session);  // [dev] the save kit's preview read and texture import, once (latched read when off)
    coop::dev::save_backups_selftest::Tick(&session);  // [dev] the save browser's backups grouping, once (latched read when off)
    coop::dev::pi3_drill::Tick(&session);  // [dev] the puppet-identity verb drill (a latched read when off)
    coop::dev::deskaudio_probe::Tick(&session);  // [dev] the desk's sound components (a latched read when off)
    coop::dev::dingus_drill::Tick(&session);  // [dev] the dingus drill (a latched enum read when off)
    coop::dev::sleep_speedup_drill::Tick(&session);  // [dev] whose sleep speeds the world up (a latched read when off)
    coop::dev::vent_probe::Tick(&session);  // [dev] the vent crawl drill (a latched read when off)
    coop::dev::miner_drill::Tick(&session);  // [dev] the mining rig drill (a latched enum read when off)
    coop::dev::fieldmask_drill::Tick(&session);  // [dev] the record field-mask drill (a latched enum read when off)
    coop::dev::flood_drill::Tick(&session);  // [dev] the basement flood drill (a latched enum read when off)
    coop::dev::pyramid_drill::Tick(&session);  // [dev] the walking pyramid drill (a latched enum read when off)
    coop::dev::soltomia_drill::Tick(&session);  // [dev] the garage Soltomia drill (a latched enum read when off)
    coop::dev::printer_drill::Tick(&session);  // [dev] the 3D printer drill (a latched enum read when off)
    coop::dev::printer_model_drill::Tick(&session);  // [dev] the printer model drill (a latched enum read when off)
    coop::dev::model_import_probe::Tick(&session);  // [dev] the model import probe (a latched enum read when off)
    coop::dev::basedmove_drill::Tick(&session);  // [dev] the based-movement drill (a latched bool read when off)
    coop::dev::kdress_drill::Tick(&session);  // [dev] the Omega outfit drill (a latched enum read when off)
    coop::dev::sound_drill::Tick(&session);  // [dev] the sound relay's drill (a latched read when off)
    coop::dev::blackfog_probe::Tick(&session);  // [dev] the black fog (a latched read when off)
    coop::dev::object_index_probe::Tick(&session);  // [dev] the object index's class callbacks (a latched read when off)
    coop::dev::class_ready_drill::Tick(&session);  // [dev] the class-ready drill (a latched enum read when off)
    coop::dev::bury_probe::Tick(&session);  // [dev] the bury lane's measure probe (a latched read when off)
    coop::dev::window_probe::Tick(&session);  // [dev] the bay window's measure probe (a latched read when off)
    coop::dev::window_drill::Tick(&session);  // [dev] the bay window's drill (a latched enum read when off)
    coop::dev::bury_drill::Tick(&session);  // [dev] the host's mounds' drill (a latched string compare when off)
    coop::dev::event_cue_drill::Tick(&session);  // [dev] the host-only world events' drill (a latched enum read when off)
    coop::dev::puppet_gravgun_drill::Tick(&session);  // [dev] the puppet gravity gun drill (a latched read when off)
    coop::dev::detector_drill::Tick(&session);  // [dev] the metal detector drill (a latched enum read when off)
    coop::dev::vending_drill::Tick(&session);  // [dev] the vending machine drill (a latched enum read when off)
    coop::dev::cremator_fuel_drill::Tick(&session);  // [dev] the cremator fuel drill (a latched enum read when off)
    coop::dev::erie_drill::Tick(&session);  // [dev] the Erie drill (a latched enum read when off)
    coop::dev::state_events_drill::Tick(&session);  // [dev] the state events drill (a latched enum read when off)
    coop::dev::picture_drill::Tick(&session);  // [dev] the custom picture drill (a latched enum read when off)
    coop::dev::claims_drill::Tick(&session);  // [dev] the claims drill (a latched enum read when off)
    coop::dev::holiday_drill::Tick(&session);  // [dev] the holidays drill (a latched enum read when off)
    coop::dev::prop_act_verb_drill::Tick(&session);  // [dev] the chest and bee box drill (a latched enum read when off)
    coop::dev::prop_act_fire_drill::Tick(&session);  // [dev] the fire drill (a latched enum read when off)
    coop::dev::prop_health_drill::Tick(&session);  // [dev] the prop health drill (a latched enum read when off)
    coop::dev::prop_tape_drill::Tick(&session);  // [dev] the tape drill (a latched enum read when off)
    coop::dev::prop_act_port_drill::Tick(&session);  // [dev] the ported families' drill (a latched string read when off)
    coop::dev::pile_take_drill::Tick(&session);  // [dev] the pile take drill (a latched enum read when off)
    coop::dev::away_drill::Tick(&session);  // [dev] the away mark's drill (a latched read when off)
    coop::dev::pd_measure::Tick(&session);  // [dev] the host-run hit measure (a latched enum read when off)
    coop::dev::add_component_probe::Tick(&session);  // [dev] the AddComponent seam probe (a latched flag read when off)
    coop::dev::opening_drill::Tick(&session);  // [dev] the opening drill (a latched flag read when off)
    coop::dev::death_seam_census::Tick();  // [dev] every element end the death seam announces (latched read when off)
    coop::dev::damage_probe::Tick();  // [dev] every player damage verb call: whose body, source, caller (latched read when off)
    coop::dev::hand_record_drill::Tick(&session);  // [dev] the held item's record drill (a latched read when off)
    coop::dev::vitals_keepalive::Tick();  // [dev] long-exposure keepalive: the host's broadcast refill and each peer's own food and sleep (latched reads when off)
}

void TickInventory(coop::net::Session& session) {
    namespace PP = coop::dev::perf_probe;
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:live_store_readout"}; coop::dev::live_store_readout::Tick(); }  // READ-ONLY observability for the live personal store (GObjStack[playerContainer.Index]) by content (no-op unless live_store_readout=1)
    { PP::Scope _s{PP::Bucket::Interactable}; ue_wrap::ScopedWalkTimer _w{"sync:inventory_pickup_drill"}; coop::dev::inventory_pickup_drill::Tick(&session); }  // dev drill: a client pockets three things through the game's own verb and rejoins with them (no-op unless its env switch is set)
}

void TickProbes(coop::net::Session& session, bool isConnected, bool isHost) {
    coop::dev::drone_probe::Install();  // dev-only delivery-drone RE probe (ini drone_probe=1; self-latches + retries until the BP class loads)
    coop::dev::drone_probe::Tick(isConnected, isHost);
    coop::dev::order_probe::Install(&session);  // ini order_probe=1; the order queue's writers and the drone's deliveries (a bool when off)
    coop::dev::store_table_probe::Tick();  // ini store_table_probe=1; ONE-SHOT: which mechanism can read a list_store row
    coop::dev::order_selftest::Tick(&session);  // ini order_selftest=1: a client's shop order, the host's daily order, each once a session
    coop::dev::bind_wait_selftest::Tick(&session);  // ini bind_wait_selftest=1: the bind wait's rules on synthetic eids, a client once its world is announced
    coop::dev::prop_tool_park_selftest::Tick();  // ini prop_props_park_selftest=1: the tool's parked states replay newest-wins, once a process
    coop::dev::meadow_selftest::Tick(&session);  // ini meadow_selftest=1: the host's row into its signal database and out, once a session
    coop::dev::delivery_census::Tick(isHost);  // ini delivery_census=1; edges only // polls drone/order/radar; with drone_probe_drive=1 ALSO auto-fires one delivery (host) / order (client)
    coop::dev::native_pile_inert_probe::Install();  // GO/NO-GO gate for nativizing the trash mirror (ini native_pile_inert_probe=1)
    coop::dev::native_pile_inert_probe::Tick(isConnected, isHost);  // spawns 1 rooted runtime chipPile, logs [INERT-PROBE] IsLive/class 60s -> does a live-ubergraph native stay inert?
    coop::dev::client_model_probe::Install();  // kel-vs-scientist side-by-side visual check (ini client_model_probe=1)
    coop::dev::client_model_probe::Tick(isConnected, isHost);  // spawns the comparison pair in front of the player -> one clean look settles the cook verdict
    coop::dev::nameplate_probe::TickSession(session);  // [dev] the nameplate probe's cost arm (a latched enum read when off)
    coop::dev::nameplate_drill::Tick(session);  // [dev] the native nameplate drill (a latched enum read when off)
    coop::dev::skin_thumb_probe::Tick(session);  // [dev] the skin thumbnail probe (a latched enum read when off)
    coop::dev::clump_probe::Tick();  // [dev] the probed clumps, their census and the mirrors' second reading (a latched read when off)
    coop::dev::clump_probe::TickRain(session);  // [dev] the host's flesh rain, the burst the probe measures (a latched read when off)
    coop::dev::clump_drill::Tick(session);  // [dev] the clump birth drill: the host's ready line, the client's marks (a latched read when off)
    coop::dev::atv_probe::Install();  // dev-only ATV rig baseline instrument (ini atv_probe=1)
    coop::dev::atv_probe::Tick(session, isHost);  // samples vehicleGetParts + vitals every 500 ms when on
    coop::dev::lightswitch_probe::Install();  // dev-only light-switch sync RE probe (ini lightswitch_probe=1)
    coop::dev::lightswitch_probe::Tick();  // one-shot synthetic flip: is SetActive blueprint-internal, and does the use verb flip both the switch and the lights
    coop::dev::light_group_census::Tick();  // dev-only READ-ONLY light-GROUP census (ini lightgroup_census=1); self-installs
    coop::dev::keypad_probe::Install();  // dev-only keypad digit-entry RE probe (ini keypad_probe=1)
    coop::dev::keypad_probe::Tick();  // synthetic inputNumber sequence -> does it append inPassword + flip isAcc
    coop::dev::build_probe::Tick(session);  // [dev] the building probe, with or without a session (a latched read when off)
    coop::dev::build_state_probe::Tick(session);  // [dev] the building-state probe, with or without a session (a latched read when off)
    coop::dev::build_identity_drill::Tick(session);  // [dev] the building identity drill (a latched read when off)
    coop::dev::building_join_drill::Tick(session);  // [dev] the building join drill (a latched read when off)
    coop::dev::wa_keep_drill::Tick(session);  // [dev] the world-actor keep drill (a latched read when off)
    coop::dev::host_keep_drill::Tick(session);  // [dev] the host-keeps drill (a latched read when off)
    coop::dev::building_state_drill::Tick(session);  // [dev] the building state drill (a latched read when off)
}

}  // namespace coop::dev::dev_lanes
