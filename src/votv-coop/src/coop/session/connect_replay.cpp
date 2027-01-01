// coop/session/connect_replay.cpp -- the host's connect replay for one slot; declared in
// coop/session/subsystems.h, whose fan-out lists call it from the world-ready answer.

#include "coop/session/subsystems.h"
#include "coop/shots/viewer_world.h"

#include "coop/world/balance_sync.h"
#include "coop/interactables/comp_sync.h"
#include "coop/interactables/console_state_sync.h"
#include "coop/interactables/desk_input_sync.h"
#include "coop/interactables/physmods_sync.h"  // desk physical-modules lane
#include "coop/interactables/oven_progress_sync.h"  // the oven's screws and lid
#include "coop/items/order_queue_sync.h"  // the delivery order queue, the host's, mirrored
#include "coop/interactables/drive_payload_sync.h"  // a drive's row, the host's
#include "coop/interactables/drive_sync.h"  // the drive slots
#include "coop/interactables/drive_rack_sync.h"  // rack storage
#include "coop/interactables/meadow_db_sync.h"  // meadow signal-DB mirror (multiset shadow + join seed)
#include "coop/interactables/desk_snd_fx.h"
#include "coop/interactables/dish_calib_sync.h"
#include "coop/interactables/dish_hashcode_sync.h"
#include "coop/interactables/dish_sync.h"
#include "coop/interactables/download_arm_sync.h"
#include "coop/interactables/sat_console_sync.h"  // the SAT console's shared commands run on the host
#include "coop/world/daily_task_sync.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/content_policy/content_lanes.h"
#include "coop/content_policy/host_list.h"
#include "coop/object_content/content.h"
#include "coop/world/email_sync.h"
#include "coop/interactables/laptop_camera.h"  // the laptop's cameras
#include "coop/interactables/laptop_power.h"  // the base computer's power level
#include "coop/interactables/laptop_tab.h"  // the tab the PC's user is on
#include "coop/photo/album_host.h"  // the photo album's join answer
#include "coop/interactables/portable_pc_lid.h"  // the portable PC's lid lane
#include "coop/interactables/floppy_slot_sync.h"
#include "coop/interactables/floppybox_sync.h"  // the disc crate LIFO lane
#include "coop/props/container_contents_sync.h"  // the world-container GObjStack slice
#include "coop/interactables/signal_catch_sync.h"
#include "coop/interactables/signal_sync.h"
#include "coop/player/hand_item.h"  // hotbar hand-item display axis (connect replay)
#include "coop/player/chair_seat.h"
#include "coop/player/sleep_sync.h"
#include "coop/world/sleep_events.h"
#include "coop/session/rig_ready.h"
#include "coop/voice/toy_voice_host.h"
#include "coop/voice/voice_chat.h"
#include "coop/save/join_window_baseline.h"  // the connect edge's removes and position corrections
#include "coop/interactables/interactable_sync.h"
#include "coop/interactables/desk_short_sync.h"
#include "coop/interactables/atv_sync.h"
#include "coop/interactables/drone_sync.h"
#include "coop/world/event_cue_sync.h"
#include "coop/creatures/firetank_sync.h"
#include "coop/creatures/furfur_haunt.h"  // a joiner is told which Furfurs show
#include "coop/creatures/creature_show_host.h"  // the shows' hooks go on before the creatures are sent
#include "coop/creatures/ambient_creature_sync.h"
#include "coop/creatures/walker_lanes.h"
#include "coop/world/ambient_fixture_sync.h"
#include "coop/comms/chat_sync.h"
#include "coop/interactables/upgrade_sync.h"
#include "coop/interactables/turbine_sync.h"
#include "coop/world/arir_rep_sync.h"
#include "coop/world/arir_tower_ship_sync.h"
#include "coop/world/flood_sync.h"
#include "coop/world/soltomia_sync.h"
#include "coop/world/host_event_presence.h"
#include "coop/world/locker_contents_sync.h"
#include "coop/world/flyover_sync.h"
#include "coop/world/hole_sync.h"
#include "coop/world/sirenpost_sync.h"
#include "coop/world/madness_sync.h"
#include "coop/world/wanderer_sync.h"
#include "coop/creatures/kerfur_dress_sync.h"
#include "coop/interactables/generator_sync.h"
#include "coop/props/printer_sync.h"
#include "coop/world/fridge_knock_sync.h"
#include "coop/world/screen_visit_sync.h"
#include "coop/world/flesh_rain_sync.h"
#include "coop/world/church_state_sync.h"
#include "coop/world/event_show_sync.h"
#include "coop/world/cave_rock_sync.h"
#include "coop/world/halloween_sync.h"
#include "coop/world/easter_sync.h"
#include "coop/world/argy_spawner.h"
#include "coop/world/skele_chair_sync.h"
#include "coop/world/story_trigger_sync.h"
#include "coop/world/skullzone_sync.h"
#include "coop/world/alien_dropper_sync.h"
#include "coop/interactables/woodchipper_chip_sync.h"
#include "coop/props/craft_sync.h"
#include "coop/interactables/woodchipper_sync.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/interactables/keypad_sync.h"
#include "coop/world/fuse_tower_rows.h"
#include "coop/world/power_grid.h"
#include "coop/world/power_panel.h"
#include "coop/world/sky_sync.h"
#include "coop/interactables/surface_wash.h"  // how clean a sink, a toilet and a shower are
#include "coop/interactables/window_sync.h"
#include "coop/interactables/garbage_bin_sync.h"
#include "coop/props/prop_food_sync.h"  // every world food's condition again
#include "coop/world/plant_sync.h"
#include "coop/props/bucket_sync.h"
#include "coop/props/child_prop_break.h"
#include "coop/world/media_device_sync.h"  // every radio again
#include "coop/props/hung_props.h"
#include "coop/props/prop_drive_host.h"    // HOST: the props a hook drags, streamed while they move
#include "coop/interactables/verb_lanes.h"  // the interactable lanes on a device's own verbs, at the script gate
#include "coop/creatures/kerfus_lanes.h"  // the plain kerfur: its brain on the host, its state and drive, its verbs
#include "coop/player/item_activate.h"
#include "coop/net/snapshot_send_scope.h"  // the divergence deletes pass the slot's join gate
#include "coop/creatures/npc_sync.h"
#include "coop/creatures/npc_world_enum.h"  // RegisterExistingWorldNpcs
#include "coop/building/building_enrol.h"  // the pieces the host already has
#include "coop/building/building_join.h"  // the pieces lost since a joiner's save was cut
#include "coop/building/building_snapshot.h"  // and what a joiner is told of them
#include "coop/world/world_actor_sync.h"  // non-Character event-actor transform mirror (sibling of npc_sync)
#include "coop/creatures/piramid_sync.h"  // piramid event choreography lane (mirror brain refused at the gate + PyramidGather)
#include "coop/player/players_registry.h"
#include "coop/props/prop_snapshot.h"
#include "coop/props/prop_nametag.h"  // the tags put on this session, again
#include "coop/player/hand_record_sync.h"  // every held item's own record
#include "coop/items/item_contents.h"  // the keys the host corrected for the joiner
#include "coop/world/cover_sync.h"  // the desk's plates and every station's door
#include "coop/props/fireext_sync.h"  // every spray, thrust and partly spent extinguisher
#include "coop/props/miner_sync.h"   // every mining rig's counts and points
#include "coop/props/wire_sync.h"    // every wire cut and drawn
#include "coop/world/alarm_sync.h"  // base radar alarm shared-world toggle
#include "coop/interactables/serverbox_sync.h"  // host-authoritative signal-server sim state
#include "coop/interactables/server_upgrade_sync.h"  // the servers' physical upgrades
#include "coop/interactables/door_dent_sync.h"  // every hit door's leaves
#include "coop/creatures/roach_sync.h"  // host-authoritative roach-infestation mirror
#include "coop/items/hook_anchor.h"
#include "coop/items/hook_retrieve.h"
#include "coop/props/dingus_sync.h"
#include "coop/world/event_active_sync.h"  // the native activeEvents registry probe
#include "coop/world/creature_event_relay.h"  // the host's creature events, carried to every client's count
#include "coop/world/ufo_sync.h"  // the paths of the UFOs still flying, and the Midas run
#include "coop/interactables/cremator_fuel.h"  // every cremator's fuel, valve and nozzle
#include "coop/props/prop_act_state.h"  // every prop of the state families (a chest, a hive)
#include "coop/props/roomba_sync.h"  // every robot cleaner's switch
#include "coop/props/velocity_stick.h"
#include "coop/props/hand_tool_show.h"
#include "coop/world/ground_hose_sync.h"
#include "coop/world/light_string_sync.h"
#include "coop/interactables/grime_decal_drain.h"
#include "coop/world/bury/bury_host.h"  // the host's mounds
#include "coop/world/spill_sync.h"
#include "coop/world/vent_crawler_sync.h"
#include "coop/world/weather_sync.h"
#include "coop/world/zero_gravity_show.h"
#include "coop/interactables/virus_screens.h"  // a virus signal's screens
#include "ue_wrap/core/hot_path_guard.h"
#include "coop/world/world_speed_sync.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstdint>

namespace coop::subsystems {

namespace {

FlushCost g_longestSignals, g_longestMails;   // over the process

void Keep(FlushCost& longest, double ms, int32_t rows) {
    if (ms >= longest.ms) longest = {ms, rows};
}

}  // namespace

void LongestBeforeSlotReady(FlushCost& signals, FlushCost& mails) {
    signals = g_longestSignals;
    mails = g_longestMails;
}

void BeforeSlotReady() {
    UE_ASSERT_GAME_THREAD("subsystems::BeforeSlotReady");
    using Clock = std::chrono::steady_clock;
    const auto msSince = [](Clock::time_point from) {
        return std::chrono::duration<double, std::milli>(Clock::now() - from).count();
    };
    Clock::time_point from = Clock::now();
    const int32_t signals = coop::signal_sync::Flush();
    const double signalsMs = msSince(from);
    from = Clock::now();
    const int32_t mails = coop::email_sync::Flush();
    const double mailsMs = msSince(from);
    Keep(g_longestSignals, signalsMs, signals);
    Keep(g_longestMails, mailsMs, mails);
    UE_LOGI("net: lists told before a slot is ready -- signal_sync %.2f ms (%d row(s)), email_sync %.2f ms (%d row(s)); "
            "-1 is a list not read",
            signalsMs, signals, mailsMs, mails);
}

// ConnectReplayForSlot is the host's response to ClientWorldReady, which a client re-fires on
// every world-change re-seed (the join double-load and a mid-session level travel), so the host
// re-asserts world state into the client's reloaded world; its keyless chipPiles, eid-only,
// re-acquire their host eid that way. The replay is idempotent (adopt snapshots, deduplicated
// mirror registration), so re-running it is correct.

void ConnectReplayForSlot(int slot) {
    if (slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    coop::shots::viewer_world::NoteReady(slot);
    UE_LOGI("net: slot %d world-ready -- replaying snapshot + flashlight + weather + peer states", slot);
    coop::rig_ready::Say("peer-world-ready", slot);
    coop::creature_show_host::Arm();  // before any creature is sent to the joiner: its states go behind its spawn
    // Before the snapshot, explicit per-key destroys for props this joiner's blob had that the
    // host's live world no longer has (grabbed or destroyed during the download and load), so the
    // client drops exactly those rather than the divergence sweep inferring the deletes. Sent inside the
    // snapshot scope (its sends skip the join gate), so the removes land before the adds. A no-op for a joiner
    // with no blob baseline, which the sweep still owns.
    {
        coop::net::SnapshotSendScope scope(slot);  // the removes are the snapshot's, so the join gate passes them
        coop::join_window_baseline::SendDivergenceDeletes(slot);
        coop::hook_retrieve::SendJoinGone(slot);  // and the hooks that ended since its save was cut: its copy goes too
        coop::dingus_sync::SendJoinFound(slot);  // and every dingus found this session: a copy bound later is marked at its bind
        coop::building_join::SendJoinGone(slot);  // and the walls, nails, posters and rugs the same way (read from the world, before the rows below are made)
        coop::prop_nametag::SendJoinTags(slot);  // and every tag put on this session, ahead of the snapshot's props: a copy its save loaded takes it, one the snapshot births waits for it
        coop::chair_seat::SendJoin(slot);  // and who sits on which chair, the same way: its copy takes its sitters at its bind
        coop::madness_sync::SendJoin(slot);  // and the madness event, ahead of its guns: a gun's copy ends itself in a world without the event
    }
    // Every dish code, sent here and held by the join gate until the snapshot completes, so a set that goes whole lands
    // before its Complete and a joined client holds the host's codes, a midnight since the capture
    // included; a set not taken whole is retried from the lane's tick and can land after it.
    coop::dish_hashcode_sync::QueueConnectBroadcastForSlot(slot);
    coop::prop_snapshot::TriggerForSlot(slot);
    coop::velocity_stick::OnPeerWorldReady(slot);  // every stuck blade's pose and what it hangs from
    coop::hand_tool_show::OnPeerWorldReady(slot);  // every held tool lit now
    coop::child_prop_break::OnPeerWorldReady(static_cast<uint8_t>(slot));  // every bunkhouse door broken in this world
    coop::bucket_sync::OnPeerWorldReady(slot);  // every bucket's water and concrete
    coop::argy_spawner::OnPeerWorldReady(slot);  // the shrimp ritual's spawner reads the player nearest it
    coop::hung_props::OnPeerWorldReady();  // the joiner's copies of what hangs are awake: each gets a row of the drive
    coop::prop_drive_host::OnPeerWorldReady();  // every driven prop's pose again, so the joiner parks the resting ones the delta gate would never send it
    coop::kerfus_lanes::OnPeerWorldReady(slot);  // and every Kerfus's on, charging and energy
    coop::sat_console_sync::OnPeerWorldReady(slot);  // every SAT console's lines and busy flag
    // Deliver the current position of any save-authoritative chipPile the host moved in this
    // joiner's connect window (the move's convert was dropped pre-world, and chipPiles carry no
    // position in the snapshot). After the snapshot, so the join gate holds it behind the snapshot's spawns; the
    // client snaps the bound native at quiescence.
    coop::join_window_baseline::FlushDivergedPositions(slot);
    coop::item_activate::QueueConnectBroadcastForSlot(slot);
    coop::weather_sync::QueueConnectBroadcastForSlot(slot);
    coop::interactable_sync::QueueConnectBroadcastForSlot(slot);  // door/light/container states
    coop::keypad_sync::QueueConnectBroadcastForSlot(slot);  // keypad states
    coop::sky_sync::QueueConnectBroadcastForSlot(slot);  // night-sky orientation, moon phase, eye
    coop::power_grid::QueueConnectBroadcastForSlot(slot);  // the generators' rows, before the panel they gate
    coop::power_panel::QueueConnectBroadcastForSlot(slot);  // the panel's canonical
    coop::fuse_tower_rows::QueueConnectBroadcastForSlot(slot);  // every tower's row
    coop::atv_sync::QueueConnectBroadcastForSlot(slot);  // ATV body pose, stamped with the host's seat and syncer (adopt=1)
    coop::drone_sync::QueueConnectBroadcastForSlot(slot);  // delivery drone pose (adopt=1)
    coop::order_queue_sync::QueueConnectBroadcastForSlot(slot);  // the delivery order queue: a reset + every queued order
    coop::turbine_sync::QueueConnectBroadcastForSlot(slot);  // wind-turbine facing/spin snap
    coop::woodchipper_sync::QueueConnectBroadcastForSlot(slot);  // every woodchipper again
    coop::woodchipper_chip_sync::SendJoin(slot);  // and each one that is chipping: the cue is an edge, the state above carries none
    coop::flood_sync::SendJoin(slot);                            // and the basement's pipes and flood
    coop::generator_sync::SendJoin(slot);                        // and every portable generator
    coop::soltomia_sync::SendJoin(slot);                         // and the garage Soltomia, read as it stands
    coop::host_event_presence::SendJoin(slot);                   // and a host-only event, while one runs
    coop::arir_rep_sync::SendJoin(slot);                         // and the Arirals' reputation
    coop::arir_tower_ship_sync::SendJoin(slot);                  // and the tower's Ariral ship, while it is up
    coop::zero_gravity_show::SendJoin(slot);                     // and the zero gravity event's ship, while it runs
    coop::world_speed_sync::SendJoin(slot);                      // and a time clock's world speed, while it stands
    coop::locker_contents_sync::SendJoin(slot);                  // and what hides in the lockers
    coop::hole_sync::SendJoin(slot);                             // and the Igetis's walk to the device, while it walks
    coop::sirenpost_sync::SendJoin(slot);                        // and the siren post's place
    coop::wanderer_sync::SendJoin(slot);                         // and the Anomalous wanderers' places
    coop::printer_sync::SendJoin(slot);                          // and every printed object
    coop::screen_visit_sync::SendJoin(slot);                     // and the main desk's visitors that stand
    coop::virus_screens::SendJoin(slot);                         // and a virus signal's screens, while they stand
    coop::skele_chair_sync::SendJoin(slot);                      // and the skeleton in the centre chair
    coop::flesh_rain_sync::SendJoin(slot);                       // and a flesh rain, while one falls
    coop::story_trigger_sync::SendJoin(slot);                    // and the skeleton's blood and the Rozital ship
    coop::skullzone_sync::SendJoin(slot);                        // and the skull ritual's state
    coop::fridge_knock_sync::SendJoin(slot);                     // and the basement fridge, while it is mid-knock
    coop::craft_sync::SendJoin(slot);                            // and every recipe the host's save learned
    coop::atv_host_sync::QueueConnectBroadcastForSlot(slot);  // every ATV's host state again
    coop::device_occupancy::QueueConnectBroadcastForSlot(slot);  // live device claims (busy table)
    coop::content_policy::content_lanes::SendJoin(slot);  // the content kinds' rows (picture table, skin), behind its save
    coop::content_policy::host_list::Owe(slot);  // then the word that the rows are every file: after the last kind's rows
    coop::object_content::OnPeerWorldReady(slot);  // the boards newer than its save: their revisions, then their pictures, after the claims they gate
    coop::download_arm_sync::QueueConnectResetForSlot(slot);  // a reset since the capture, ahead of the desk's seed: the game's order is reset, catch, arm
    coop::console_state_sync::QueueConnectBroadcastForSlot(slot);  // sky-signal snapshot + desk adopt
    coop::desk_input_sync::SendDialHoldersToSlot(slot);  // who holds each dial, with its speed: a joiner mid-turn must refuse the second hand
    coop::desk_input_sync::SeedPingAttributionFromMachine();  // a SOLO host's ping edge is absorbed unwired (PollOnce gated on connected) -- re-derive from ground truth so a mid-ping joiner gets the FSM-hold
    coop::desk_snd_fx::QueueConnectBroadcastForSlot(slot);  // desk loop-sound ground truth (a mid-loop joiner gets the ON)
    coop::physmods_sync::QueueConnectBroadcastForSlot(slot);  // canonical module array (ground truth over save drift)
    coop::garbage_bin_sync::QueueConnectBroadcastForSlot(slot);  // every garbage container again
    coop::oven_progress_sync::QueueConnectBroadcastForSlot(slot);  // each oven's screws out and lid off
    coop::media_device_sync::QueueConnectBroadcastForSlot(slot);  // every radio again
    coop::props::prop_food_sync::QueueConnectBroadcastForSlot(slot);  // every world food's condition again
    coop::plant_sync::QueueConnectBroadcastForSlot(slot);  // every plant again
    coop::drive_sync::QueueConnectBroadcastForSlot(slot);  // slot lines
    coop::drive_payload_sync::QueueConnectBroadcastForSlot(slot);  // every drive row that differs from its class default
    coop::drive_rack_sync::QueueConnectBroadcastForSlot(slot);  // rack canonicals (AFTER the payloads -- the shipped seed order, all on the Default lane)
    coop::meadow_db_sync::QueueConnectBroadcastForSlot(slot);  // the seedDelta(h) join seed (blob-instant snapshot vs live)
    coop::signal_sync::QueueConnectBroadcastForSlot(slot);  // the join-window saved-signal seed, both signs
    coop::email_sync::QueueConnectBroadcastForSlot(slot);  // the join-window email seed, both signs
    coop::signal_catch_sync::QueueConnectBroadcastForSlot(slot);  // the in-flight catch replay (the identity half) and the kind-2 state seed
    coop::laptop_power::QueueConnectBroadcastForSlot(slot);  // the PC's power level, behind the wall power
    coop::laptop_tab::QueueConnectBroadcastForSlot(slot);  // the tab the PC's user is on
    coop::laptop_camera::QueueConnectBroadcastForSlot(slot);  // the camera the laptop lit
    coop::album_host::QueueConnectBroadcastForSlot(slot);  // where the photo album ends, and what changed in it since the cut
    coop::portable_pc_lid::QueueConnectBroadcastForSlot(slot);  // every open portable PC lid
    coop::floppybox_sync::QueueConnectBroadcastForSlot(slot);  // one canonical per live box
    coop::props::container_contents_sync::QueueConnectBroadcastForSlot(slot);  // one slice per live world container (principle 8 anchor over the join snapshot)
    coop::dish_sync::QueueConnectBroadcastForSlot(slot);  // the dish snapshot -- AFTER the desk rows + the catch seed (same ordered lane)
    coop::download_arm_sync::QueueConnectArmForSlot(slot);  // an armed machine's ARM row, after the catch's seed and the dish snapshot
    coop::dish_calib_sync::QueueConnectBroadcastForSlot(slot);  // every dish's precision, the joiner's seed
    coop::sleep_sync::QueueConnectBroadcastForSlot(slot);  // the host's sleeping flag + every peer's rest state that is not awake
    coop::sleep_events::QueueConnectBroadcastForSlot(slot);  // the host's waiting dreamer, or none
    coop::comp_sync::QueueConnectBroadcastForSlot(slot);  // the refiner's seed (CompState + CompData)
    coop::voice_chat::ReplayPeerStatesToSlot(slot);  // voice mute/disabled states and the radios' jam -> joiner
    coop::window_sync::QueueConnectBroadcastForSlot(slot);  // base-window clean (adopt=1)
    coop::surface_wash::QueueConnectBroadcastForSlot(slot);  // the sinks, toilets and showers changed since this world began
    coop::npc_world_enum::RegisterExistingWorldNpcs(slot);  // pre-existing/level-load NPCs (the save's kerfur) -> the peers already in; the joiner (slot) is skipped, its connect broadcast below sends it and it adopts its twin
    coop::building_enrol::EnrolLivePieces();  // the level's and the save's walls, nails, posters and rugs get rows (after the join's deletes above, which read the world, never rows)
    coop::building_snapshot::SendPiecesToSlot(slot);  // and every piece with a row goes to the joiner, then the replay's end: held behind the prop snapshot's spawns
    coop::npc_sync::QueueConnectBroadcastForSlot(slot);  // existing NPCs -> joiner
    coop::kerfur_dress_sync::SendJoin(slot);  // and every Omega's outfit, dressed or not: its copies are told by eid first, and a copy not bound yet holds the word
    coop::firetank_sync::EnrolStanding();  // a Firetank from the host's save is on the lane before the next line reads it
    coop::world_actor_sync::QueueConnectBroadcastForSlot(slot);  // existing event WorldActors -> joiner
    coop::furfur_haunt::QueueConnectBroadcastForSlot(slot);  // and which Furfurs show: held for a copy not made yet
    coop::flyover_sync::SendJoin(slot);  // the drop saucers the host has and what of them and the UFO is shown: found by the copies just sent
    coop::event_show_sync::OnPeerWorldReady(slot);  // the standing event actors read the nearest player
    coop::cave_rock_sync::OnPeerWorldReady(slot);  // the Antibreather's cave as it stands, its spawner served again
    coop::halloween_sync::OnPeerWorldReady(slot);  // and the count of Halloween pumpkins
    coop::easter_sync::QueueConnectBroadcastForSlot(slot);  // where the ominous bunny stands with its eggs
    coop::balance_sync::SendCurrentToSlot(slot);  // host's current balance
    coop::upgrade_sync::SendCurrentToSlot(slot);  // and the upgrade levels: the joiner's save was taken at the handshake
    coop::daily_task_sync::SendCurrentToSlot(slot);  // and the daily task: a change in its load window was hashed but never sent to it
    // The host-to-client apply-blob push is not here: this fires at ClientWorldReady, after the
    // joiner loaded its world, so the blob would miss the pre-materialise hook; the host tick's
    // connect-edge detector drives it pre-world instead. No join teleport here either: the
    // joiner places itself at its world appearance, and a host teleport at world-ready
    // overwrote it, since world-ready arrives after the client has placed itself. The teleport
    // helper stays for the admin bring-to-host action. Then catch the new client up to the
    // existing peers' item state.
    coop::item_activate::ReplayPeerStatesToSlot(slot);
    // Existing peers' hand items to the joiner, as display mirrors.
    coop::hand_item::ReplayPeerStatesToSlot(slot);
    // One EventSnapshot per in-flight registry entry; the joiner replays the replay-safe rows with
    // the active override.
    coop::event_active_sync::SendJoinSnapshotForSlot(slot);
    // Each creature's count, after its NPC spawn (the queue above, same lane): the joiner applies a count at the bind.
    coop::creature_event_relay::SendJoinSnapshotForSlot(slot);
    // Every held item's own record, for its hand mirrors.
    coop::hand_record_sync::SendJoinSnapshotForSlot(slot);
    // The keys of the joiner's own items whose number the host corrected, again: its profile may have been built before them.
    coop::item_contents::SendJoinSnapshotForSlot(slot);
    // The rolled path of each ambient UFO still flying, after its world-actor spawn; the Midas run while it flies.
    coop::ufo_sync::SendJoinSnapshotForSlot(slot);
    // Every robot cleaner's switch; one that runs is followed through the drive stream.
    coop::roomba_sync::SendJoinSnapshotForSlot(slot);
    // Every cremator's fuel, valve and nozzle.
    coop::cremator_fuel::SendJoinSnapshotForSlot(slot);
    // Every treasure chest's and bee box's state, as a snapshot.
    coop::prop_act_state::SendJoinSnapshotForSlot(slot);
    // Every repeater toy's voice: whose recording it holds, who plays or streams.
    coop::voice::toy::host::SendJoin(slot);
    // The desk's back plates and every transformer station's door.
    coop::cover_sync::SendJoinSnapshotForSlot(slot);
    // Every spray, every thrusting extinguisher and every partly spent charge.
    coop::fireext_sync::SendJoinSnapshotForSlot(slot);
    // Every GPU mining rig's counts, points and heat.
    coop::miner_sync::SendJoinSnapshotForSlot(slot);
    // Every wire cut this session and every one drawn, behind the snapshot's props and the pieces they tie.
    coop::wire_sync::SendJoinSnapshotForSlot(slot);
    // Every hit door's leaves, where the host's hits left them.
    coop::door_dent_sync::SendJoinSnapshotForSlot(slot);
    // The alarm lane's late-join answer: the current alarm state, unconditionally, so a mid-alarm
    // joiner starts its klaxon on arrival.
    coop::alarm_sync::QueueConnectBroadcastForSlot(slot);
    coop::serverbox_sync::QueueConnectBroadcastForSlot(slot);  // current server state to the joiner
    coop::server_upgrade_sync::QueueConnectBroadcastForSlot(slot);  // every box's upgrade level
    coop::floppy_slot_sync::QueueConnectBroadcastForSlot(slot);  // every device slot, the laptop's file quad behind the laptop's: the joiner's world came from a save frozen before the first insert
    coop::verb_lanes::ConnectReplayForSlot(slot);  // the verb lanes' seeds: every corded prop's cord link
    coop::hook_anchor::QueueConnectBroadcastForSlot(slot);  // anchored hooks the joiner's save capture missed; it dedups by key
    coop::roach_sync::QueueConnectBroadcastForSlot(slot);  // current roach population to the joiner
    // The piramid lane's late-join answer: re-send an in-flight gather commit to the slot, after
    // the world-actor and NPC snapshots above, since the replay's eid lookups need the joiner's
    // mirrors; its retry window absorbs drain skew.
    coop::piramid_sync::QueueConnectBroadcastForSlot(slot);
    // The cue lane's late-join answer: re-send the live cosmetic cue emitters, so a mid-shower
    // joiner replays the emitter.
    coop::event_cue_sync::QueueConnectBroadcastForSlot(slot);
    coop::alien_dropper_sync::QueueConnectBroadcastForSlot(slot);  // the horde's saucer: down, and its power given
    coop::ambient_creature_sync::QueueConnectBroadcastForSlot(slot);  // every tree again
    coop::ambient_fixture_sync::QueueConnectBroadcastForSlot(slot);  // every hole, branch and warp arrow again
    coop::walker_lanes::OnPeerWorldReady(slot);  // every held walker's pose and the player it hunts, to the joiner alone: its copy holds the state until it is born
    // The chat lane's late-join answer: the lobby's chat record, oldest first, one message per
    // line. It lands retained on the joiner: arriving in a lobby must not replay a conversation
    // you were not in across your screen; it is there when you open the chat.
    coop::chat_sync::QueueConnectBroadcastForSlot(slot);
    coop::spill_sync::QueueConnectBroadcastForSlot(slot);  // every live spill again
    coop::grime_decal_drain::OnResetEdge(slot);  // and the slot's drain of every grime decal's bind begins, behind the words above (a re-announce is this edge again)
    coop::bury_host::OnResetEdge(slot);  // and the slot's drain of every mound the host holds begins (a re-announce is this edge again)
    coop::ground_hose_sync::QueueConnectBroadcastForSlot(slot);  // every hose again
    coop::light_string_sync::QueueConnectBroadcastForSlot(slot);  // the whole set of hung strings of lights
    coop::church_state_sync::SendJoin(slot);  // the angry church's anger and harvests as they stand
    coop::vent_crawler_sync::QueueConnectBroadcastForSlot(slot);  // the vent crawl's state, when one began in this world
    coop::desk_short_sync::SendCurrentToSlot(slot);  // the base computer, when the host's is shorting at this ready edge
}

}  // namespace coop::subsystems
