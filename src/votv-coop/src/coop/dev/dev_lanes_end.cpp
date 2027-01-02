// coop/dev/dev_lanes_end.cpp -- see coop/dev/dev_lanes.h. The two calls of a session's end; dev_lanes.cpp holds the
// starts and the ticks.

#include "coop/dev/console_drill.h"  // [dev] the SAT consoles' drill
#include "coop/dev/gray_box_drill.h"  // [dev] a guest's walk into the gray cut-outs' box
#include "coop/dev/dev_lanes.h"
#include "coop/dev/director/director.h"  // EndWalks: a drill's walks end with their session
#include "coop/dev/sleep_speedup_drill.h"  // [dev] whose sleep speeds the world up, one arm per value of the host's row
#include "coop/dev/away_drill.h"      // [dev] a player who is away says so, and the plates show it
#include "coop/dev/blackout_drill.h"  // [dev] a blackout on both peers, for the lanes' dev probe
#include "coop/dev/container_join_drill.h"  // [dev] an edit no world-ready peer could take reaches the joiner
#include "coop/dev/container_writer_probe.h"  // [dev] a container writer the container lane never saw
#include "coop/dev/container_selftest.h"  // [dev] container-lane e2e circle (organic addLoot)
#include "coop/dev/container_view_drill.h"  // [dev] a container view closes as its opener leaves reach
#include "coop/dev/container_intent_drill.h"  // [dev] a client takes from a shared container by the player's click
#include "coop/dev/join_prop_loss_drill.h"  // [dev] a client's physics break and a position rekey at the join, measured on both peers
#include "coop/dev/pr64_drill.h"  // [dev] a client's E on a host-owned coin and a drive box's lid, measured on both peers
#include "coop/dev/container_route_census.h"  // [dev] each container verb counted by the route on its stack
#include "coop/dev/container_route_drill.h"  // [dev] the census drill: each route driven once on a client
#include "coop/dev/door_drill.h"  // [dev] whether a remote player counts in a door's own sensor
#include "coop/dev/door_drill_dent.h"  // [dev] the door drill's dent arms
#include "coop/dev/rack_birth_drill.h"  // [dev] a rack born holding rows reaches the client, which sends no op
#include "coop/dev/burn_revive_drill.h"  // [dev] a client who dies burning is revived with no fire
#include "coop/dev/rename_drill.h"  // [dev] a name changed during a session
#include "coop/dev/gameover_drill.h"  // [dev] a revive after a Bad Sun's death leaves no game-over sequence
#include "coop/dev/skin_muffle_drill.h"  // [dev] a skin's body muffles no sound
#include "coop/dev/dead_body_drill.h"  // [dev] a dead player's body lies on the other screens
#include "coop/dev/end_drill.h"  // [dev] the ends the engine tells four lanes
#include "coop/dev/self_end_drill.h"  // [dev] the drill of the props that end themselves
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
#include "coop/dev/prop_syncer_drill.h"  // [dev] a client syncs a prop its own interaction moves: kick and forge, judged by the host and an observer
#include "coop/dev/sack_drill.h"  // [dev] a client's point sack is paid by the host, once
#include "coop/dev/equip_drill.h"  // [dev] every empty equipment slot takes an item, on either peer
#include "coop/dev/carried_drill.h"  // [dev] a guest's filled containers across a rejoin
#include "coop/dev/pack_probe.h"  // [dev] what putting on a backpack does on a live world
#include "coop/dev/pack_drill.h"  // [dev] the drill of the backpack hand-over
#include "coop/dev/hook_retrieve_drill.h"  // [dev] a client takes back an anchored hook, through the host
#include "coop/dev/nametag_drill.h"  // [dev] a prop's nametag is the host's, on every peer
#include "coop/dev/server_upgrade_drill.h"  // [dev] a client's install and take-out at a server box
#include "coop/dev/skin_rig_drill.h"  // [dev] a kerfur skin's rig reads only scene templates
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
#include "coop/dev/atm_drill.h"          // [dev] a client's ATM use is the host's
#include "coop/dev/money_drill.h"        // [dev] what the host counts of a guest's money items
#include "coop/dev/award_drill.h"  // [dev] an award pays once per save, whoever completes it
#include "coop/dev/coffee_drill.h"  // [dev] the coffee devices pressed on a client and the maker's state, judged by the host's word
#include "coop/dev/grid_drill.h"  // [dev] the power grid: a client's presses and repair, the host's break and lockout
#include "coop/dev/tower_drill.h"  // [dev] the coordinate towers: the host's break, a client's repair, a joiner's copy
#include "coop/dev/pi3_drill.h"  // [dev] a creature spawned at a still peer's puppet is not served as this machine's player
#include "coop/dev/show_census.h"  // [dev] the census of what creatures show
#include "coop/dev/command_drill.h"  // [dev] a typed command is run by the host and answered privately
#include "coop/dev/mv_drill.h"  // [dev] the /mv commands end to end against a seeded permission store
#include "coop/dev/stats_probe.h"  // [dev] every player stat read, written and restored in one frame, and the game's status effects added, listed and removed
#include "coop/dev/stat_order_drill.h"  // [dev] the host orders and queries a client's stats and effects and checks every answer
#include "coop/dev/chat_drill.h"  // [dev] the chat checks, judged in memory
#include "coop/dev/drill_chat.h"  // [dev] the drills' queued chat lines, paced to the host's talk rule
#include "coop/dev/mirror_sim_census.h"  // [dev] the guest's prop copies that do not simulate
#include "coop/dev/l10n_drill.h"  // [dev] the interface language, judged on each peer
#include "coop/dev/cheat_drill.h"  // [dev] the host's and the players' cheat tools, end to end
#include "coop/dev/ban_drill.h"  // [dev] the host bans a joined client by the moderation verb
#include "coop/dev/hint_row_probe.h"  // [dev] where each hint row stands and when its width was read
#include "coop/dev/message_places_drill.h"  // [dev] where the host's rules and the players' choices put the lines, three peers
#include "coop/dev/message_colours_drill.h"  // [dev] where each kind of line goes by default and its colour in the chat, two peers
#include "coop/dev/shots_drill.h"  // [dev] a client's shot judged by the host and shown to a watcher, three peers
#include "coop/dev/rpg_guidance_drill.h"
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
#include "coop/dev/echo_drill.h"  // [dev] echo cancellation takes the game's own sound out of the microphone
#include "coop/dev/coast_drill.h"  // [dev] a crate a hand lets go of rests alike on both peers
#include "coop/dev/letgo_release_delay.h"  // [dev] the coast drill's held release
#include "coop/dev/constraint_join_drill.h"  // [dev] what a constraint ties to a driven prop gets a row and converges
#include "coop/dev/feedback_probe.h"  // [dev] every hint and 2D sound this peer makes, logged by role
#include "coop/dev/kerfur_seat_probe.h"  // [dev] which seat sees a kerfur radial command, logged by role
#include "coop/dev/requester_feedback_exercise.h"  // [dev] the requester feedback's hint, raised inside a scope for slot 1
#include "coop/dev/floppy_selftest.h"  // [dev] the disc-into-server media transfer, driven
#include "coop/dev/food_clock_probe.h"  // the food record's arrival catch-up and the two clocks behind it
#include "coop/dev/hand_drop_selftest.h"  // [dev] a prop through a hand and back out, driven
#include "coop/dev/hookdrag_selftest.h"  // [dev] a prop dragged by a hook, driven
#include "coop/dev/kerfur_colour_drill.h"  // [dev] a guest sees the host's coloured kerfur and Omega
#include "coop/dev/break_blast_drill.h"  // [dev] a guest breaks props that blast
#include "coop/dev/dropper_drill.h"  // [dev] the horde's saucer helps every player
#include "coop/dev/goose_drill.h"  // [dev] a guest breaks a goose plush
#include "coop/dev/guest_acts_drill.h"  // [dev] what a guest takes, breaks, plants and unhooks is done by the host
#include "coop/dev/charger_drill.h"  // [dev] one battery charger for two players
#include "coop/dev/ask_stuck_drill.h"  // [dev] which held cause leaves a guest's takes unanswered
#include "coop/dev/snowman_drill.h"  // [dev] a snowman is one for the host and its guest
#include "coop/dev/kerfur_convert_drill.h"  // [dev] a kerfur turned off and on, by a client and by the host
#include "coop/dev/kerfur_serve_drill.h"  // [dev] the host runs a client's Omega commands for that client
#include "coop/dev/kerfus_drill.h"  // [dev] a client turns the plain kerfur on and off through the host
#include "coop/dev/kerfus_throw_drill.h"  // [dev] the host throws the Kerfus; the client watches its copy
#include "coop/dev/zero_gravity_drill.h"  // [dev] the zero-gravity event on a host and a guest
#include "coop/dev/kerfur_menu_drill.h"  // [dev] a kerfur turned on through its menu event, nested in a watched body
#include "coop/dev/keypad_drill.h"  // [dev] whether a client's typing lands on the host's verdict on both copies
#include "coop/dev/lid_drill.h"  // [dev] the portable PC's lid, opened on the host and closed on the client
#include "coop/dev/subject_drill.h"  // [dev] a remote insert leaves the local player's grab alone
#include "coop/dev/light_drill.h"  // [dev] whether a client's switch press moves the host's group, and never its own
#include "coop/dev/lookat_aim_drill.h"  // hold a peer's aim on a resting prop, so the churn probe has a reading
#include "coop/dev/lookat_churn_probe.h"  // how often the interaction UI's look-at set is rebuilt under a held aim
#include "coop/dev/meadow_selftest.h"  // [dev] a row into the host's signal database and out, the client's copy following
#include "coop/dev/midnight_drill.h"  // [dev] the host's midnight on demand, awake or inside the host's own sleep
#include "coop/dev/sleep_drill.h"  // [dev] a host's native sleep and a client's rest at the native rate, measured
#include "coop/dev/sleep_events_drill.h"
#include "coop/dev/badsun_drill.h"  // [dev] a peer's own Bad Sun copy against its own clock, measured
#include "coop/dev/event_relay_drill.h"  // [dev] the host's creature event in a client's count, read through the relay
#include "coop/dev/creature_hit_drill.h"  // [dev] a parked creature's hit delivered to a client, a client's hit on it judged by the host
#include "coop/dev/hostile_drill.h"  // [dev] the receive boundary: a client forges malformed packets, the host judges
#include "coop/dev/deskaudio_probe.h"   // [dev] the signal desk's sound components: spatial or not
#include "coop/dev/vent_probe.h"   // [dev] a crouched player's steps counted on the other peer
#include "coop/dev/dingus_drill.h"   // [dev] the dingus drill: a dingus found on one peer is found on every peer
#include "coop/dev/flood_drill.h"   // [dev] the basement flood is the host's on every peer: burst, mend, far, join
#include "coop/dev/pyramid_drill.h"   // [dev] the walking pyramid's brain is the host's and its gather reaches the client
#include "coop/dev/soltomia_drill.h"   // [dev] the garage Soltomia on every machine: show, join
#include "coop/dev/printer_drill.h"   // [dev] a 3D print is the host's job and every peer draws it: host-print, client-print, stand-in, join-mid
#include "coop/dev/printer_model_drill.h"  // [dev] a printer model the guest lacks crosses, shows and is refused when broken
#include "coop/dev/model_import_probe.h"  // [dev] probe: what the game's importer does with a printer model
#include "coop/dev/kdress_drill.h"   // [dev] an Omega's outfit and its pat: put-on, take-off, pat, birth and join judged on both peers
#include "coop/dev/bury_drill.h"   // [dev] the host's mounds' drill: four arms and their reds
#include "coop/dev/window_drill.h"   // [dev] the bay window's draw stream: both targets compared pixel for pixel
#include "coop/dev/vending_drill.h"   // [dev] a vending machine's coins, buys and stock are the host's
#include "coop/dev/cremator_fuel_drill.h"   // [dev] the cremator's fuel, valve and nozzle are the host's
#include "coop/dev/erie_drill.h"   // [dev] the living Erie is the host's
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
#include "coop/dev/opening_drill.h"   // [dev] a guest's opening of an order box and a burger is the host's
#include "coop/dev/vacuum_drill.h"  // [dev] a guest's vacuum takes what it pulls in
#include "coop/dev/native_spawn_probe.h"  // [dev] every allowlisted creature a Blueprint graph spawns here
#include "coop/dev/hand_record_drill.h"  // [dev] a held item's record on the other players' mirrors of that hand, judged by the host
#include "coop/dev/miner_drill.h"  // [dev] the mining rig drill: use, claim, record and join, judged by the host
#include "coop/dev/desk_dial_drill.h"  // [dev] the desk's polarity dial turned by the clients, judged by the host
#include "coop/dev/fieldmask_drill.h"  // [dev] a client's record intent against the fields a lane owns: camera, kerfus and drop
#include "coop/dev/bind_wait_selftest.h"  // [dev] the bind wait's rules on stated inputs
#include "coop/dev/pile_late_load.h"   // [dev] the late-load seam: one save-loaded clump kept aside until its row defers
#include "coop/dev/pile_defer_drill.h"  // [dev] a joiner's real pile deferrals counted and their outcome checked, the host comparing poses
#include "coop/dev/pile_orphan_drill.h"  // [dev] a pile and a clump the host loses after the capture must be gone from the joiner after its sweep
#include "coop/dev/pile_twin_drill.h"  // [dev] a joiner binds each of two piles a few millimetres apart to its own element
#include "coop/dev/pile_take_drill.h"  // [dev] a take from a trash pile is the host's, its arms
#include "coop/dev/floppy_fill_drill.h"  // [dev] a box full at first sight shows its discs
#include "coop/dev/jointed_damage_drill.h"  // [dev] a client's swing breaks the secret wall for everyone
#include "coop/dev/open_container_drill.h"  // [dev] what an open container holds rides it on every machine
#include "coop/dev/chamber_drill.h"
#include "coop/dev/chipscrap_drill.h"  // [dev] a client scoops a trash pile with a shovel, the host judging the counts
#include "coop/dev/child_release_drill.h"  // [dev] a let-go door on a prop that stands still
#include "coop/dev/disc_take_drill.h"  // [dev] a gripped disc's files reach the pocket
#include "coop/dev/deck_row_drill.h"  // [dev] a deck play waits for its saved row
#include "coop/dev/placed_end_drill.h"  // [dev] a prop placed again within one round trip keeps its contents
#include "coop/dev/soap_drill.h"  // [dev] a soap bar's uses are the host's
#include "coop/dev/bucket_fill_drill.h"  // [dev] water a client's carried bucket takes is the host's
#include "coop/dev/craft_drill.h"  // [dev] a client's craft at a workbench is the host's, its book told quietly
#include "coop/dev/content_proof.h"  // [dev] the whiteboard proof legs: board, claim, cross, claimjoin, handoff, cap, share, hostile
#include "coop/dev/order_selftest.h"  // exercise host-side order pricing end to end
#include "coop/dev/physmods_drill.h"  // [dev] the host takes the module that is used, on every peer and after a rejoin
#include "coop/dev/desk_blast_drill.h"  // [dev] the blasts of a desk that is on
#include "coop/dev/laptop_camera_drill.h"  // [dev] the laptop's cameras: picks, aim, names, a TV, a kerfur, a rejoin
#include "coop/dev/photo_album_drill.h"  // [dev] the laptop's photo album: pictures, prints, deletions, a rejoin
#include "coop/dev/impact_damage_probe.h"  // [dev] what impactDamage receives, logged per call
#include "coop/dev/build_probe.h"  // [dev] the nail, wall and poster measured: damage routes, brick overlap
#include "coop/dev/build_state_probe.h"  // [dev] how a nail, a wall and a poster are born, changed and found
#include "coop/dev/prop_birth_key_probe.h"  // the place/birth seam's key timing and drain exits
#include "coop/dev/oven_progress_drill.h"  // [dev] the oven's screws and lid raised on one screen, read on the other
#include "coop/dev/falling_body_drill.h"  // [dev] the body saucer's falling body on a guest
#include "coop/dev/cookier_drill.h"  // [dev] the Cookier's walk on every machine
#include "coop/dev/possessor_drill.h"  // [dev] a client's kerfus possessor digs and possesses nothing
#include "coop/dev/screen_visit_drill.h"  // [dev] the main desk's visitors on every machine
#include "coop/dev/child_prop_drill.h"  // [dev] a bunkhouse door breaks on every machine
#include "coop/dev/join_pose_drill.h"  // [dev] a joiner seen at once under a flesh rain
#include "coop/dev/flesh_rain_drill.h"  // [dev] the host's flesh rain falls on every player
#include "coop/dev/argy_drill.h"  // [dev] the shrimp ritual's spawner, set off by a client
#include "coop/dev/egg_pile_drill.h"  // [dev] Wolfgang's egg pile, fed by a guest
#include "coop/dev/shrimp_eater_drill.h"  // [dev] the Arirals' shrimp judged when it is eaten
#include "coop/dev/pried_drill.h"  // [dev] a plank, a radiator and a security TV pried, judged from the host
#include "coop/dev/wisp_zap_drill.h"  // [dev] the Thunder Wisp's zap on the clients
#include "coop/dev/velocity_stick_drill.h"  // [dev] a thrown blade's stick, judged from the host
#include "coop/dev/garbage_gun_drill.h"  // [dev] a client's garbage gun, judged from the host
#include "coop/dev/hand_tool_drill.h"  // [dev] a client's held tools, judged from the host
#include "coop/dev/bulk_drill.h"  // [dev] the bulk transfer's rules, each judged at its event
#include "coop/dev/pry_drill.h"  // [dev] a stuck pryable pried off its wall, watched on both peers
#include "coop/dev/rollover_watch.h"  // [dev] the day rollover: its verbs, the pulses' consumers, the day numbers and the hash digest
#include "coop/dev/spawn_match_probe.h"  // the fuzzy-match candidate set and adoption watch
#include "coop/dev/swinger_drill.h"  // [dev] what a dragged hinge door shows on the other peers
#include "coop/dev/two_hands_drill.h"  // [dev] what a door two players pull shows
#include "coop/dev/toggle_drill.h"  // [dev] whether a toggle device's state crosses both ways
#include "coop/dev/strike_drill.h"  // [dev] a lightning strike is one for every player
#include "coop/dev/world_roll_drill.h"  // [dev] the day's world rolls: the host's crosses, a client's own is refused
#include "coop/dev/crowbarpry_drill.h"   // [dev] a client pries a board, its crowbar judged on the host
#include "coop/dev/bucket_drill.h"  // [dev] a bucket's water and a bag's units are the host's: each verb judged on both peers
#include "coop/dev/skin_load_drill.h"  // [dev] what custom skins cost: making, frame time, memory
#include "coop/dev/ragdoll_body_drill.h"  // [dev] how a viewer shows a fallen peer: rises, ends, recovers, joins, the receive caps
#include "coop/dev/wisp_hunt_drill.h"  // [dev] a killer wisp hunts the client it picked
#include "coop/dev/gray_ball_drill.h"  // [dev] a Gray and a scout ball look and sound on a client
#include "coop/dev/world_speed_drill.h"
#include "coop/dev/skullzone_drill.h"
#include "coop/net/session.h"

namespace coop::dev::dev_lanes {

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
    coop::dev::sleep_events_drill::OnDisconnect();  // [dev] a host whose last guest left before the verdict says so
    coop::dev::sleep_speedup_drill::OnDisconnect();  // [dev] back to the first phase, the host's nightmare chance restored
    coop::dev::badsun_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::event_relay_drill::OnDisconnect();  // [dev] the client's steps back to the first; the host keeps its krampus
    coop::dev::creature_hit_drill::OnDisconnect();  // [dev] the client's steps back to the first; the host keeps its creature
    coop::dev::hostile_drill::OnDisconnect();  // [dev] back to WaitArm; a rejoin re-arms
    coop::dev::world_roll_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::strike_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::kerfur_menu_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::kerfur_convert_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::kerfur_colour_drill::OnDisconnect();  // [dev] back to the first step, unless the host's session lives on
    coop::dev::kerfus_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::kerfus_throw_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::zero_gravity_drill::OnDisconnect();  // [dev] back to the start
    coop::dev::kerfur_serve_drill::OnDisconnect();  // [dev] back to the first phase
    coop::dev::door_drill::OnDisconnect();  // [dev] the door list and readings belong to one world
    coop::dev::door_drill_dent::OnDisconnect();  // [dev] the dent arms' door and judging belong to one world
    coop::dev::toggle_drill::OnDisconnect();  // [dev] the device and its phase belong to one world
    coop::dev::swinger_drill::OnDisconnect();  // [dev] the lids, the walk and the counters belong to one world
    coop::dev::two_hands_drill::OnDisconnect();  // [dev] the lid, the walk and the counters belong to one world
    coop::dev::blackout_drill::OnDisconnect();  // [dev] the panel and the phase belong to one world
    coop::dev::light_drill::OnDisconnect();  // [dev] the switch, its group and the phase belong to one world
    coop::dev::keypad_drill::OnDisconnect();  // [dev] the keypad and the legs belong to one world
    coop::dev::container_view_drill::OnDisconnect();  // [dev] the ATV, the view and the walks belong to one world
    coop::dev::container_intent_drill::OnDisconnect();  // [dev] the target, the screen and the walk belong to one session
    coop::dev::join_prop_loss_drill::OnDisconnect();  // [dev] the cans, the pair and the steps belong to one session
    coop::dev::impact_damage_probe::OnDisconnect();  // [dev] the session's call count is said and cleared
    coop::dev::opening_drill::OnDisconnect();  // [dev] the drill's steps start over
    coop::dev::vacuum_drill::OnDisconnect();  // [dev] back to the first step, its ask seam unset
    coop::dev::build_probe::OnDisconnect();  // [dev] the steps and the peers' marks start over; the world records stay
    coop::dev::build_state_probe::OnDisconnect();  // [dev] the steps and the peers' marks start over
    coop::dev::feedback_probe::OnDisconnect();  // [dev] the window's dropped count is said
    coop::dev::kerfur_seat_probe::OnDisconnect();  // [dev] the session's call counts are said and cleared
    coop::dev::requester_feedback_exercise::OnDisconnect();  // [dev] the once-latch clears
    coop::dev::pr64_drill::OnDisconnect();  // [dev] the arm's steps and its walk belong to one session
    coop::dev::container_route_drill::OnDisconnect();  // [dev] the fixtures and the steps belong to one session
    coop::dev::container_route_census::OnDisconnect();  // [dev] the census reports and starts over
    coop::dev::physmods_drill::OnDisconnect();  // [dev] the module drill starts over in the next session
    coop::dev::desk_blast_drill::OnDisconnect();  // [dev] the desk blast drill starts over in the next session
    coop::dev::laptop_camera_drill::OnDisconnect();  // [dev] starts over; a host whose last guest left keeps its run
    coop::dev::photo_album_drill::OnDisconnect();  // [dev] the same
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
    coop::dev::skin_rig_drill::OnDisconnect();  // [dev] a session's clock belongs to it
    coop::dev::server_drill::OnDisconnect();  // [dev] the same for the server break drill
    coop::dev::camera_drill::OnDisconnect();  // [dev] a rejoin's client walks to the camera again
    coop::dev::goose_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::break_blast_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::dropper_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::guest_acts_drill::OnDisconnect();  // [dev] every part back to its first step
    coop::dev::charger_drill::OnDisconnect();  // [dev] back to the first step, unless the host's session lives on
    coop::dev::ask_stuck_drill::OnDisconnect();  // [dev] every held cause is let go, back to the first step
    coop::dev::snowman_drill::OnDisconnect();  // [dev] the guest's step is dropped with its session
    coop::dev::sleepingbag_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::notebook_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::camera_state_drill::OnDisconnect();  // [dev] a rejoin's client reads the camera again
    coop::dev::console_drill::OnDisconnect();  // [dev] it starts over with its session
    coop::dev::gray_box_drill::OnDisconnect();  // [dev] it starts over with its session
    coop::dev::sat_console_drill::OnDisconnect();  // [dev] the steps and the host's counts belong to one session
    coop::dev::calib_drill::OnDisconnect();  // [dev] a rejoin's peers run their legs again
    coop::dev::drive_drill::OnDisconnect();  // [dev] the same for the drive drill
    coop::dev::late_join_drill::OnDisconnect();  // [dev] a rejoin's client prints its tallies again
    coop::dev::download_drill::OnDisconnect();  // [dev] the same for the download drill
    coop::dev::rack_birth_drill::OnDisconnect();  // [dev] a rejoin's peers run the drill again
    coop::dev::burn_revive_drill::OnDisconnect();  // [dev] a rejoin's client runs the drill again
    coop::dev::rename_drill::OnDisconnect();  // [dev] puts the name back
    coop::dev::gameover_drill::OnDisconnect();  // [dev] a rejoin's peers run the drill again
    coop::dev::skin_muffle_drill::OnDisconnect();  // [dev] back to the first step, the player's own skin back on
    coop::dev::dead_body_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::end_drill::OnDisconnect();  // [dev] back to the first leg, its reds disarmed
    coop::dev::self_end_drill::OnDisconnect();  // [dev] back to the first leg, its guard, red and calendar put back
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
    coop::dev::atm_drill::OnDisconnect();  // [dev] a session's steps belong to it
    coop::dev::money_drill::OnDisconnect();  // [dev] the client's run of a second host starts here; the host's legs end
    coop::dev::award_drill::OnDisconnect();  // [dev] a session's steps belong to it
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
    coop::dev::rpg_guidance_drill::Reset();  // [dev] the flight's steps start over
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
    coop::dev::pile_twin_drill::OnDisconnect();  // [dev] a rejoin's client judges again
    coop::dev::floppy_fill_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::jointed_damage_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::open_container_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::chamber_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::chipscrap_drill::OnDisconnect();  // [dev] the walk is cancelled; a host that passed waits for the joiner
    coop::dev::child_release_drill::OnDisconnect();  // [dev] the host's claim ends, the steps start over
    coop::dev::disc_take_drill::OnDisconnect();  // [dev] the drill's steps start over
    coop::dev::deck_row_drill::OnDisconnect();  // [dev] the drill's steps start over
    coop::dev::placed_end_drill::OnDisconnect();  // [dev] the drill's steps start over
    coop::dev::soap_drill::OnDisconnect();  // [dev] the drill's steps start over
    coop::dev::bucket_fill_drill::OnDisconnect();  // [dev] the drill's steps start over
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
    coop::dev::skin_load_drill::OnDisconnect();  // [dev] its bodies, pins, mounts and worker taken away, the frame rate given back
    coop::dev::miner_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::fieldmask_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::body_push_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::setdown_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::voice_engine_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::echo_drill::OnDisconnect();  // [dev] the drill's rows, capture and tap go back
    coop::dev::coast_drill::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::letgo_release_delay::OnDisconnect();  // [dev] a held release dies with its session
    coop::dev::constraint_join_drill::OnDisconnect();  // [dev] a rejoin runs the drill again (a c2 host keeps its set)
    coop::dev::vent_probe::OnDisconnect();  // [dev] a rejoin runs the drill again
    coop::dev::deskaudio_probe::OnDisconnect();  // [dev] a rejoin judges the desk again
    coop::dev::pry_drill::OnDisconnect();  // [dev] back to the first step, the watch emptied
    coop::dev::crowbarpry_drill::OnDisconnect();  // [dev] the host's board is destroyed, both halves start over
    coop::dev::oven_progress_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::skullzone_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::world_speed_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::falling_body_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::cookier_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::possessor_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::screen_visit_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::child_prop_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::join_pose_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::flesh_rain_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::argy_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::egg_pile_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::shrimp_eater_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::pried_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::wisp_zap_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::velocity_stick_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::garbage_gun_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::hand_tool_drill::OnDisconnect();  // [dev] back to the first step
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
    coop::dev::wisp_hunt_drill::OnDisconnect();  // [dev] back to the first step
    coop::dev::gray_ball_drill::OnDisconnect();  // [dev] back to the first step
}

}  // namespace coop::dev::dev_lanes
