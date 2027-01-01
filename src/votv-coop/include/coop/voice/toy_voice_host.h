// coop/voice/toy_voice_host.h -- the host's side of the repeater toy's voice, by the rules of
// coop/voice/toy_voice_table: the one table that decides, the asks and their answers, the states to all, and the
// ends by event (a toy's element, a player who leaves, the host's mute, the session). Game thread unless said.
#pragma once

#include "coop/voice/toy_voice_table.h"

#include <cstdint>

namespace coop::net {
class Session;
struct ToyVoiceAskPayload;
struct ToyVoiceStatePayload;
}

namespace coop::voice::toy::host {

// Any number of times: what it registers, it registers once. `here` takes each state for the host's own machine.
using StateSink = void (*)(const coop::net::ToyVoiceStatePayload& state);
void Install(coop::net::Session* session, StateSink here);
// HOST: a client's press or word (ReliableKind::ToyVoiceAsk), and the host's own machine's words as slot 0.
void OnAsk(const coop::net::ToyVoiceAskPayload& ask, int senderSlot);
// HOST: the host's own press. Game: the game's own function goes on; alone, the toy is the game's whole with no entry,
// and for record and stream over a held recording, whose entry goes.
// Ours: judged and told here; `selfRefusal` (the voice is off, no microphone, muted by themselves) refuses it first.
Taker OwnPress(void* toy, Op op, Reason selfRefusal);
// HOST: a prop element ended, and its entry with it (coop/voice/toy_voice_client calls it on every machine).
void OnElementEnded(uint32_t eid);
void OnPeerLeft(int slot);
void SendJoin(int slot);  // the table, to a joiner whose world is ready
void OnSessionEnd();
// Whether `slot`'s toy voice plays now, so a toy frame of theirs passes the host. Any thread.
bool Plays(int slot);

}  // namespace coop::voice::toy::host
