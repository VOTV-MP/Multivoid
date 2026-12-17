// coop/creatures/npc_montage_relay.h -- a creature's montage starts on every client's copy as it starts on the host's.
//
// A creature's Blueprint plays its animations through PlayMontageCallbackProxy::CreateProxyObjectForPlayMontage (the
// hunting Ariral's grab, eat and throw on its `throwhands`, a zombie's swing). That call runs where the creature's graph
// runs: on the host's creature, and on a client's copy only where its graph still runs there, from that copy's own
// decisions. HOST: a post hook on the call notes the proxy it returns, and the next tick reads the montage that proxy's
// anim instance plays on an Npc element and sends its start once (`NpcMontage`: the element, the mesh component's
// name, the montage, its section, rate and position); it is a start, not a stream, and the copy plays it out with its
// own animation. CLIENT: the copy plays that montage on the named component (Montage_Play, then its section), and a
// native pre hook on the same call refuses a start the copy's own graph makes before it plays (the call returns null),
// so the host's decisions are the only ones shown. Classes whose montages
// already cross on a lane of their own are left out on both sides (kOwnLane in the .cpp). Late join: nothing is sent; a
// start is a second or two of animation, and the joiner's copy shows the next one.
#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct NpcMontagePayload;
}  // namespace coop::net

namespace coop::npc_montage_relay {

void Install(coop::net::Session* session);

// Installs the hooks once the function resolves (retried each tick until they latch), arms the refusal while a client
// session runs, then sends (HOST) the starts noted since the last tick. Game thread.
void Tick();

// CLIENT: the host's montage start, played on the copy. Game thread (event_feed drain).
void OnReliable(const coop::net::NpcMontagePayload& p);

void OnDisconnect();

// DEV-DRILL ONLY: what the lane has done in this process, read by coop/dev/arir_drill. Game thread.
struct Counters {
    uint32_t seen = 0;          // HOST: starts read on an Npc element of no own lane (sent or, with the red, not)
    uint32_t sent = 0;          // HOST: of those, sent
    uint32_t played = 0;        // CLIENT: the host's starts played on a copy
    uint32_t lastPlayedEid = 0; // CLIENT: the element of the last one played
    uint32_t ownRefused = 0;    // CLIENT: a start a copy's own graph made, refused
    uint32_t ownRan = 0;        // CLIENT: one let run (the copy red alone)
};
const Counters& GetCounters();

}  // namespace coop::npc_montage_relay
