// coop/voice/radio_peers.h -- every player's radio as every peer knows it: whether their walkie-talkie is switched on with a charge,
// told in RadioState when it changes and to a joiner, whether they let their old phrases be played again (voice.no_echo), and what
// the way to the tower costs them, worked out here from where they stand (coop/voice/radio_signal). A player whose own voice is
// turned off tells it all the same. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct RadioStatePayload;
}  // namespace coop::net

namespace coop::voice::radio_peers {

struct State {
    bool  known = false;   // the player is here and has told theirs
    bool  on = false;      // a walkie-talkie switched on, charged
    bool  tower = false;   // the radio tower lets a radio through (or the rule needs none)
    float loss = 1.f;      // 0 at the tower, 1 where nothing is left
};
State Of(int slot);

// This player let the others keep and play their old phrases. False until they said so.
bool EchoAllowed(int slot);

// Every pump tick of a session: tells this player's own when it changed.
void Tick(coop::net::Session& session);

void OnState(const coop::net::RadioStatePayload& p, int slot);
// Host: every player's to a joiner.
void SendJoin(int slot);
void OnDisconnectSlot(int slot);
void OnDisconnect();

// [dev] As voice.no_echo set for the rest of the run.
void DrillForbid();

// Whoever keeps a player's phrases is told when they forbid it.
void SubscribeForbidden(void (*fn)(int slot));

}  // namespace coop::voice::radio_peers
