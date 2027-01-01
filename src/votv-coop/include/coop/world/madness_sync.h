// coop/world/madness_sync.h -- the madness combat event is the host's, and every player fights it.
//
// The console's madness.combat (a host command) spawns madnessCombatMaster_C: it gives five fun guns at player 0's feet,
// shows a kill count and plays a track, rolls grunts (prop_grunt_C) within 50 m of player 0 at a rising rate, and when
// the track ends shows the score, breaks every grunt and ends.
// HOST: the master's start is sent; each ready player gets the five guns at its feet, once in the event, by the name it
// proved at admission; a roll of the master's tick is one grunt per zone, a zone being the players within 100 m of one
// another, made about one of them and chasing that one (coop/creatures/served_player), and the bonus grunt of a fourth
// kill is one, in the zone whose turn it is; each kill sends the count and the track's end sends the end. A player who is
// dead or on a visited map makes no zone and is not given guns until it stands again. With a second master run over the
// first, the later one's end is the event's; a master gone without its end is ended for the guests with its last count.
// CLIENT: the start spawns a copy of the master, which shows the count and plays the track. It rolls nothing, its guns are
// refused at their births, and only the host's word ends it. The copy must stand before any of the guns' copies: such a gun
// destroys itself at its begin play in a world with no master. So a joiner is told the start ahead of the prop snapshot;
// its track then plays from where the host's is. Game thread.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::madness_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueMadnessStart = 190;  // x: the seconds the host's event has run
inline constexpr uint32_t kCueMadnessScore = 191;  // x: the host's kill count
inline constexpr uint32_t kCueMadnessEnd = 192;    // x: the host's final kill count

void Install(coop::net::Session* session);

// HOST: the guns still owed. CLIENT: a count that came before the copy's own stood. Nothing to do while no event runs.
void Tick();

// A client's receiver: true when the cue was this lane's. A start at 0 s is a master's birth and replaces a standing
// copy, so the screen counts the running master's kills; the cue names no master, so a later start keeps the copy.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: the running event, to a joiner at its world-ready, ahead of the prop snapshot (coop/session/connect_replay).
void SendJoin(int slot);

// CLIENT: this world is announced; the count that waited for the old world's copy is dropped (SendJoin tells it anew).
void OnClientWorldReady();

// CLIENT: whether `source` is this machine's copy of the host's master, whose births coop/world/shared_births refuses.
bool IsCopy(void* source);

namespace dev {
// [dev] HOST: whether the running event has decided `slot`'s guns for its present connection (coop/dev/madness_drill).
bool GunsDecided(int slot);
}  // namespace dev

void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::madness_sync
