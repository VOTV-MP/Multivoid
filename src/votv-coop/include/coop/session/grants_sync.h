// coop/session/grants_sync.h -- the projected grants cross the wire: the host computes its own and
// sends each client its own (ReliableKind::PermissionGrants), at the client's proof, on a change of
// the host's permission model, of its cheats setting or of the world's mode, and past an expiry in the
// model; the client stores what it is sent (coop/session/local_grants). The projected table and its
// rules are coop/permissions/grants_core.h.
// Precedents for sending a client its own answer: Source replicates sv_cheats, the server owns the
// value and the client reads its local copy for its local debug features (FCVAR_CHEAT and
// FCVAR_REPLICATED, reference/source-sdk-2013/src/public/tier1/iconvar.h:51,57-62; WireFrameMode,
// reference/source-sdk-2013/src/game/client/view.h:65-90); MTA pushes a per-client switch
// (TOGGLE_DEBUGGER, reference/mtasa-blue/Client/mods/deathmatch/logic/rpc/COutputRPCs.cpp:21-27).
// Shapes only.
#pragma once

#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"

namespace coop::session::grants_sync {

// Game thread, every pump tick: on the host, computes the host's own bits and each proved client's
// when the answers are due, and sends a client its bits when it holds none or holds others. A
// client does nothing.
void HostTick(coop::net::Session& session);

// Dev only, set by the command drill's red arm (command_drill=permred) and cleared at its end; off by
// default. While on, a client that was already sent bits is sent those same bits on every tick, whatever
// the host's model says now: the host's stale write the drill's client must catch. Game thread.
void DevForceStaleSend(bool on);

// Dev only: true once the host has sent the client in `slot` its first bits. The red arm engages its override only
// after it, since the override resends what was sent. Game thread.
bool BitsSentTo(int slot);

// HOST: whether the client in `slot` was last told it holds `n`; true while it was told nothing yet, since it then acts by its own
// answer. For a request whose sender's own machine refuses it without the right. Game thread.
bool MayHold(int slot, coop::permissions::grants::Projected n);

// Game thread, the state family's receiver: a client takes its own bits from the host.
void HandleGrants(coop::net::Session& session, const coop::net::Session::ReliableMessage& msg);

}  // namespace coop::session::grants_sync
