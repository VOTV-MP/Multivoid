// coop/session/rig_ready.h -- the one log line a test rig waits on.
//
// A rig that waits a fixed number of seconds for a peer wastes the run when the peer is ready
// sooner and measures nothing when it is not, so each peer says when it has reached a milestone.
// Every other log line may be reworded; this one is a contract with tools outside the tree:
//   rig: READY <milestone>[ slot=<n>]
//   hosting            the host's session is up and its world has settled, once per session
//   world-ready        this client announced ClientWorldReady: its world is up, its registry is
//                      coherent and the load's tail has settled; the host's replay has NOT arrived
//   joined             this client's join is over: the host's snapshot is applied and the join
//                      cover is down. The line to wait on before driving a client
//   peer-world-ready   the host took a client's ClientWorldReady and is replaying to slot <n>
//   solo-world         a gameplay world with NO session, from the menu ([dev] menu_autoload)
// A milestone is said every time it is reached: a client says `world-ready` again after a world
// change, the host says `peer-world-ready` for every join and rejoin.

#pragma once

#include "coop/dev/connwords_drill.h"
#include "coop/dev/dependency_dump.h"
#include "coop/dev/hint_feed_drill.h"
#include "coop/dev/join_cover_drill.h"
#include "coop/dev/flashlight_setup.h"
#include "coop/dev/guest_sets_drill.h"
#include "coop/dev/join_minimized_drill.h"
#include "coop/dev/language_drill.h"
#include "coop/dev/join_resend_drill.h"
#include "coop/dev/mod_settings_drill.h"
#include "coop/dev/mute_drill.h"
#include "coop/dev/radio_rule_drill.h"
#include "coop/dev/netstats_drill.h"
#include "coop/dev/voice_lines_drill.h"
#include "coop/dev/voice_key_drill.h"
#include "coop/dev/ping_drill.h"
#include "coop/dev/ping_perf.h"
#include "coop/dev/world_rules_drill.h"
#include "coop/dev/world_cheats_drill.h"
#include "coop/dev/content_button_drill.h"
#include "coop/dev/offline_drill.h"
#include "coop/dev/pause_players_drill.h"
#include "coop/dev/ragdoll_body_drill.h"
#include "coop/dev/rig_verdict_selftest.h"
#include "coop/dev/solo_tilde_drill.h"
#include "ue_wrap/core/log.h"
#include "coop/subscription/subscriber_list.h"

namespace coop::rig_ready {

// Each milestone reaches the drills and probes Say calls directly below (test code), then the list.
//
// The milestone list (rig_ready.cpp). Thread: the caller's. Four milestones are said on the game thread (hosting,
// world-ready, joined, peer-world-ready), and solo-world on the menu-autoload thread the timeline thread starts.
// Order: the order added, after the test-code calls above. Add sites, all but the last in the boot sequence before the
// timeline thread and any session exist: coop::mods_drill and then coop::mods_notice, which tells the player of the other mods;
// coop::dev::presented_frame at its first ask, which judges the present hook at the first of hosting, world-ready and
// solo-world with the window not minimized, reading only atomics and the window's state, so a call off the game thread
// is safe; ui::pause_players::Install, whose OnMilestone acts on hosting and joined only, as do the first two; then
// coop::plate_right::Install, coop::permissions::rights_told::Install and coop::cheats::world_cheats::Install, all on
// joined only; coop::dev::tick_probe::OnBoot when its row is on, which stores the time of the first hosting,
// world-ready or solo-world in an atomic. The save tests (harness/autotest/autotest_saveui) add theirs last, on the
// timeline thread before the client's queued dial runs. Every Say comes after those, so no replay is owed.
extern subscription::SubscriberList<const char*> milestones;

inline void Say(const char* milestone) {
    UE_LOGI("rig: READY %s", milestone);
    coop::dev::dependency_dump::OnMilestone(milestone);
    coop::dev::flashlight_setup::OnMilestone(milestone);
    coop::dev::rig_verdict_selftest::OnMilestone(milestone);
    coop::dev::solo_tilde_drill::OnMilestone(milestone);
    coop::dev::join_minimized_drill::OnMilestone(milestone);
    coop::dev::ragdoll_body_drill::OnMilestone(milestone);
    coop::dev::connwords_drill::OnMilestone(milestone);
    coop::dev::offline_drill::OnMilestone(milestone);
    coop::dev::pause_players_drill::OnMilestone(milestone);
    coop::dev::mod_settings_drill::OnMilestone(milestone);
    coop::dev::hint_feed_drill::OnMilestone(milestone);
    coop::dev::netstats_drill::OnMilestone(milestone);
    coop::dev::voice_lines_drill::OnMilestone(milestone);
    coop::dev::world_rules_drill::OnMilestone(milestone);
    coop::dev::join_cover_drill::OnMilestone(milestone);
    coop::dev::join_resend_drill::OnMilestone(milestone);
    coop::dev::ping_drill::OnMilestone(milestone);
    coop::dev::ping_perf::OnMilestone(milestone);
    coop::dev::content_button_drill::OnMilestone(milestone);
    coop::dev::voice_key_drill::OnMilestone(milestone);
    coop::dev::mute_drill::OnMilestone(milestone);
    coop::dev::radio_rule_drill::OnMilestone(milestone);
    coop::dev::language_drill::OnMilestone(milestone);
    coop::dev::world_cheats_drill::OnMilestone(milestone);
    coop::dev::guest_sets_drill::OnMilestone(milestone);
    milestones.Call(milestone);
}
inline void Say(const char* milestone, int slot) {
    UE_LOGI("rig: READY %s slot=%d", milestone, slot);
    coop::dev::dependency_dump::OnMilestone(milestone);
    coop::dev::flashlight_setup::OnMilestone(milestone);
    coop::dev::rig_verdict_selftest::OnMilestone(milestone);
    coop::dev::solo_tilde_drill::OnMilestone(milestone);
    coop::dev::join_minimized_drill::OnMilestone(milestone);
    coop::dev::ragdoll_body_drill::OnMilestone(milestone);
    coop::dev::connwords_drill::OnMilestone(milestone);
    coop::dev::offline_drill::OnMilestone(milestone);
    coop::dev::pause_players_drill::OnMilestone(milestone);
    coop::dev::mod_settings_drill::OnMilestone(milestone);
    coop::dev::hint_feed_drill::OnMilestone(milestone);
    coop::dev::netstats_drill::OnMilestone(milestone);
    coop::dev::voice_lines_drill::OnMilestone(milestone);
    coop::dev::world_rules_drill::OnMilestone(milestone);
    coop::dev::join_cover_drill::OnMilestone(milestone);
    coop::dev::join_resend_drill::OnMilestone(milestone);
    coop::dev::ping_drill::OnMilestone(milestone);
    coop::dev::ping_perf::OnMilestone(milestone);
    coop::dev::content_button_drill::OnMilestone(milestone);
    coop::dev::voice_key_drill::OnMilestone(milestone);
    coop::dev::mute_drill::OnMilestone(milestone);
    coop::dev::radio_rule_drill::OnMilestone(milestone);
    coop::dev::language_drill::OnMilestone(milestone);
    coop::dev::world_cheats_drill::OnMilestone(milestone);
    coop::dev::guest_sets_drill::OnMilestone(milestone);
    milestones.Call(milestone);
}

}  // namespace coop::rig_ready
