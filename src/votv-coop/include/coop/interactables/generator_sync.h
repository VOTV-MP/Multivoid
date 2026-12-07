// coop/interactables/generator_sync.h -- a portable generator's fuel and its on/off are the host's, on every peer.
//
// prop_generatorP_C keeps `fuel` and `isActive`; a gas can fills it (gascanFuel, or a can in its fuelIn box; both end in
// fuelup), action 8 runs tryActivate, activateOutlets powers its sockets at every on/off change, and its tick burns the fuel.
// HOST: a client's pour or press is an intent (GeneratorIntent), queued per sender at a bounded rate and judged -- the world
// ready, key and class, a living sender in reach, and for a pour the can (hand or carried; a carried one bounds it) and the tank's
// room -- then done on the host's copy; a refused intent is answered with the state. The host's own changes are announced by
// the watches on activateOutlets and fuelup and sent at that event (GeneratorState), and a running generator's again at each
// edge of the host's world time step (the sleep's start and end). No timer: the burn is the tick's `fuel -= seconds / 40`,
// which every copy runs from the same fuel and switch on its own world's step. A joiner gets every state at its ready edge.
// The generic prop record does not carry the class (prop_save_data::DeclareClassOwnedElsewhere): this lane judges its writes.
// CLIENT: its pour runs on its copy and is asked; its press and a can in the fuel box are refused (coop/interactables/
// generator_gate); a state is written with activateOutlets on a change, and one for an unbound key is held and applied when
// the prop lane resolves it. Game thread.

#pragma once

#include <string>

namespace coop::net {
class Session;
struct GeneratorPayload;
}  // namespace coop::net

namespace coop::generator_sync {

// Store the session, register the host's watches and the client's gate. Called at each session start.
void Install(coop::net::Session* session);

// The watches settled and said; the host serves its senders' intents and sends its changed generators; the client retries the
// states it holds. Game thread, once per pump tick.
void Tick();

// A client's receiver: the host's generator.
void OnState(const coop::net::GeneratorPayload& p);

// The host's receiver: a client's pour or press.
void OnIntent(int senderSlot, const coop::net::GeneratorPayload& p);

// HOST: every generator's state, to a joiner at its ready edge.
void SendJoin(int slot);

// A generator left the world: the host's table forgets it. Game thread.
void NoteDestroyed(void* actor);

// What the generator drill reads of the lane, counted at the host's effects (an intent done or refused, the newest refusal's
// reason, the join's calls and states) and at a client's writes (a state applied, a state held). Game thread.
struct DrillView {
    unsigned long long pours = 0, presses = 0, refused = 0, refusedCan = 0, refusedEmpty = 0;   // host
    unsigned long long clamped = 0, answers = 0, statesSent = 0;             // host
    unsigned long long joinCalls = 0, joinSent = 0;                          // host: SendJoin's calls, the states it queued
    unsigned long long applied = 0, held = 0;                                // client
    const char* lastRefusal = "";
};
DrillView ReadForDrill();

// A join state SendJoin queued, and a state a copy applied, for the generator of this key alone: a drill of one generator is
// not covered by another's. Game thread.
unsigned long long JoinSentFor(const std::wstring& key);
unsigned long long AppliedFor(const std::wstring& key);

// The session ended: everything is forgotten.
void OnDisconnect();

}  // namespace coop::generator_sync
