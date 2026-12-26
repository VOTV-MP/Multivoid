// coop/creatures/wisp_attack_sync.h -- Killer Wisp coop, host side.
//
// killerwisp_C's grab and kill verbs always hit the LOCAL player: they call getMainPlayer(), never
// the `Target` the blueprint acquired. So on the host, once per net-pump tick, this module picks each
// wisp's victim among the host pawn and the puppets in range, reachable and alive, writes it to
// `Target` and has the blueprint walk to it. A pick of the host is the blueprint's own kill. For a
// client the blueprint's reach question, which asks about the host, is answered no at the script-body
// gate, so it never grabs the host instead; this module closes the wisp on the client itself and on
// contact relays the grab to the victim's slot and the tear to everyone. A hunt ends with the wisp:
// after a client's grab window, or once the host it killed lives again. A grabbed client is no
// candidate until it has died and lives again, and its revive protection has run out. A wisp that
// kills a kerfur or a hound is watched for that NPC's blueprint-internal self-destroy, which no
// observer sees, so the mirrors despawn with it.
//
// Each stage carries its reasoning beside the code in wisp_attack_sync.cpp. Game thread.

#pragma once

#include "coop/session/subsystems.h"  // DisconnectEdge

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::wisp_attack_sync {

// Cache the session, watch the wisp's reach and scan at the script-body gate, and listen for a
// remote player's death and return. Idempotent; the watches register by name and the gate resolves
// them, so they need no wait for the class. Call this every net-pump tick like the other Install()s.
void Install(coop::net::Session* session);

// Host per-tick pick, close and relay. A no-op off the host; with no peer connected it only lifts and
// despawns the wisps whose grab window still runs. On the host it walks the tracked Npc set -- small,
// never GUObjectArray -- and runs the victim selector for every killer wisp in it, which is a range
// and line-of-sight test per candidate plus one Target write, whether or not one is closing. Game thread.
void Tick();

// Clear per-session state: the victim picks, the closing and grab windows, the holds. When the
// last guest left, the open grab windows stay and Tick ends them with the host alone.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

// The occupant of `slot` left: its hold and protection are forgotten, so a new guest in it starts clean. Game thread.
void OnPeerLeft(uint8_t slot);

// [dev] For wisp_hunt_drill. The next pick takes `slot` when it is a candidate, in place of the roll; no pick takes the
// slot of DevNeverPick. The reds leave the reach question unanswered, leave a pick unwalked (the walk under way stopped),
// or ignore the hold and the protection of a victim. A session's end clears all of them. Game thread.
void DevPickFirst(uint8_t slot);
void DevNeverPick(uint8_t slot);
void DevSetReds(bool noAnswer, bool noWalk, bool noHold);

// HOST: a killer wisp holds the guest in `slot`: its grab was relayed there and the wisp is not yet despawned. Game
// thread.
bool HoldsSlot(uint8_t slot);

// [dev] What the lane has done on this host, for the drills: grabs relayed to a client, wisps despawned at their
// window's deadline, picks made, walks started, reach questions answered no, scans cancelled, and wisps ended after the host they
// killed lived again. Counted for the life of the process. Game thread.
struct Counters {
    uint32_t grabsRelayed = 0, despawns = 0;
    uint32_t picks = 0, walks = 0, reachAnswers = 0, scanCancels = 0, hostEnds = 0;
};
Counters Read();

}  // namespace coop::wisp_attack_sync
