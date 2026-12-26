// coop/world/alarm_sync.h -- the base radar alarm as a shared-world toggle.
//
// The map carries more than one trigger_alarm_C; ours is the one keyed 'alarmTrigger', which
// owns the wiring. It goes ON from the screen test's radar sweep and from crafting a snusk
// loaf, and OFF from the radar panel's lever and the screen test's own resets. runTrigger is
// natively IDEMPOTENT -- it returns when IntToBool(index) already equals `active` -- and it
// fans out the WHOLE alarm: the basement grate, lib_C::setEvent, the alarm lamps, the klaxon
// loop and the ceiling lamps' flicker.
//
// Every native call site dispatches runTrigger EX_LocalVirtualFunction, which is
// ProcessEvent-invisible, so this lane watches the body at the script gate and reads
// trigger_alarm_C.active either side of it.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct AlarmStatePayload;
}  // namespace coop::net

namespace coop::alarm_sync {

// Cache the session and register the body watch. Resolution (class + active offset + runTrigger) is lazy in Tick.
void Install(coop::net::Session* session);

// Per net-pump tick, game thread, on BOTH roles: applies a queued wire state once the trigger is
// ready, and sends the change the watch kept. The host broadcasts it to everyone -- that is the
// canonical fanout. A client sends its own local change (its scan fired early, or its player
// pressed Stop) to the host, which applies it natively and broadcasts from its own watch.
void Tick();

// HOST, game thread, at a joiner's world-ready edge: send the current state to this slot,
// unconditionally, so a mid-alarm joiner starts its klaxon on arrival.
void QueueConnectBroadcastForSlot(int slot);

// Game thread (event_feed drain): a peer's alarm state, applied as a reflected
// runTrigger(nullptr, active) on the local trigger. We dispatch that through ProcessEvent
// ourselves, so the blueprint-internal invisibility does not matter, and the native idempotency
// breaks every echo loop. A client applies the host's; the host keeps each client's newest request,
// applies a changed one at a pace and lets its own watch broadcast.
void OnReliable(const coop::net::AlarmStatePayload& payload, int senderPeerSlot);

// HOST, game thread, each event_feed update after the reconcile: a client's request owed by its pace is applied
// once a token refills, unless the trigger already holds it.
void PayOwed(coop::net::Session& session);

// Test/dev seam: post a game-thread native runTrigger(active) on the LOCAL trigger -- the
// lane's own watch then detects and sends, so an e2e exercises the shipping path
// (harness/autotest/autotest_alarmforce; RULE-2-exempt diagnostics).
void DevForce(bool active);

// Instruments (the world_latest drill, coop/dev/hostile_drill_world), game thread: how many of a client's requests
// the host applied from `slot`, and this peer's trigger state (false when the trigger is unresolved or unbound).
uint32_t ClientApplies(int slot);
bool ReadLocalActive(bool& out);

// Teardown: drop the cached trigger and anything owed, clear the session.
void OnDisconnect();

}  // namespace coop::alarm_sync
