// coop/session/subsystems.h -- the sync-module wiring registry.
//
// The one place that knows EVERY coop sync module, fanning the five lifecycle moments out to
// them: the observer install, the per-joiner connect replay, the per-slot disconnect cleanup,
// the aggregate session teardown and the per-tick gameplay chain. The fan-out lists are what
// every new feature edits, and they belong to one owner: kept in the pump, the
// disconnect-edge and death-teardown lists drifted into two near-identical hand-maintained
// copies.
//
// net_pump stays the per-tick ORCHESTRATOR -- connection edges, death policy, the reaper, the
// puppet drive -- and calls in here at the right moments. A new sync feature wires itself in
// HERE (Install and TickGameplay, plus DisconnectAll and optionally ConnectReplayForSlot, which
// lives in connect_replay.cpp) and never touches net_pump. The MTA shape: CClientManager owns the sub-manager list and fans
// DoPulse, connect and disconnect out to them, keeping the pump thin.

#pragma once

#include <cstddef>

namespace coop::net { class Session; }

namespace coop::subsystems {

// Top-level observer orchestrator: retried each tick. Idempotent --
// each subsystem's own Install() short-circuits once it has succeeded.
// Called from net_pump::Tick AND from the non-net "play" scenario branch
// in harness.cpp (single-instance hands-on play also wants the local
// grab/prop/weather/npc/item observers running for solo-play behavioural
// parity with networked play). Game thread only.
void Install(coop::net::Session& session);

// The HOST's per-joiner connect replay (the snapshot bracket and every connect-time state
// broadcast), fired by the joiner's ClientWorldReady in event_feed and NOT by the connect
// edge: a menu-mode joiner is connected long before it has a world to land this on. Game
// thread, on the event_feed drain.
void ConnectReplayForSlot(int slot);

// CLIENT -> HOST (slot 0) connect edge: announce LOCAL flashlight state so
// the host can show it on our puppet; send the save-transfer request if this
// join armed one (menu-mode browser join); open OUR world-ready send gate
// toward the host immediately (the HOST always has a world -- the gate exists
// for host->joiner traffic).
void ClientConnectEdge(coop::net::Session& session);

// Per-slot disconnect cleanup: abort the slot's in-flight streams (the snapshot drain, the
// save transfer), close its world-ready send gate, and drain the subsystems holding per-slot
// state. Shared by the per-slot disconnect edge AND the local-death teardown, which is why it
// is one function: as two, the death path omitted the save-transfer cancel and the gate close,
// so a host dying mid-transfer left the stream armed for the rest of the session. Does NOT
// touch the slot's puppet -- the caller owns those.
void DisconnectSlot(coop::net::Session& session, int slot);

// Aggregate teardown: every subsystem with session-wide state (the per-slot
// edge above handles per-slot state). Stashed state belongs to the now-dead
// session; replaying it on the next session (possibly a different machine
// after IP change) would carry wrong-peer state. A fresh snapshot enqueues on
// the next connected edge. Shared by the all-peers-gone disconnect edge AND
// the local-death synchronous teardown.
//
// Which edge it is: SessionEnd is the stopped session's teardown (net_pump::TearDownSession), where everything goes.
// LastPeerLeft is a host whose last client left and whose session lives on: what the peers' presence held goes and
// what the host owns stays (MTA: a player's quit deletes that player's element alone). The dispatcher knows the edge
// and says it once; a lane that keeps host-owned state takes it as its OnDisconnect's parameter.
enum class DisconnectEdge { SessionEnd, LastPeerLeft };
struct DisconnectStats {
    size_t initProcessedDropped = 0;  // prop_lifecycle dedupe entries dropped
    size_t snapPending = 0;           // un-enumerated snapshot candidates cleared
};
DisconnectStats DisconnectAll(DisconnectEdge edge);

// The session's hold on the script gate; the session is the gate's owner while it runs, and no lane
// enables or disables it. Taken by net_pump::Tick on every tick of a running session, so the gate is on
// from the session's first tick, ahead of a joining client's world load, and never without a session,
// so solo play keeps it off. Released by DisconnectAll, which every session end reaches through
// net_pump::TearDownSession (an aborted join included) on the SessionEnd edge; a session that lives on past a
// DisconnectAll (a host whose last client left) keeps the hold. Both idempotent. Game thread.
void HoldSessionGate();
void ReleaseSessionGateHold();

// The lanes whose watches must see a world load, installed with the gate hold from the session's first tick: a
// client connects at the menu and then loads the host's save, and a lane installed with the world (Install, once
// the local body exists) would arm after the load it has to see. The refiner's is one: a joiner's restore of a
// saved decode is refused inside it. The hit delivery (player_hit) stores its session here too. Idempotent. Game thread.
void InstallLoadWatchers(coop::net::Session& session);

// Per-tick gameplay-world subsystem chain: the connect-broadcast retry drains,
// every module's poll/apply Tick, the NPC pose stream/mirror, the trash
// death-watches, and the dev probes. The caller gates this on worldUp (all of
// it acts on gameplay-world state that cannot exist at the menu) and passes
// `fleeing` so the transition-window gate (g_fleeing || join_progress::Active)
// can suppress the death-watch destroy false-positives during stream-out.
void TickGameplay(coop::net::Session& session, bool isConnected, bool isHost,
                  bool fleeing);

}  // namespace coop::subsystems
