// coop/creatures/let_go_request.h -- a guest asked to let go of what they hold, for a creature of the host's.
//
// A guest's hand is their own machine's, so the host asks (coop/player/player_hit's ForceDrop), and the answer is the
// thing they held, born at the host from their drop, beside their puppet. MTA's server takes the item itself
// (TakeWeapon, reference/mtasa-blue/Server/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:4978); a guest's hand
// is their own machine's here, so it is asked, and its answer is what the server's check falls on. One request a slot
// is open at a time, the first asker's. It waits 3 s; a hold that let a request run out is not asked about again,
// while one the guest lay down on is.
//
// Coop layer; game thread.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::let_go_request {

// Where a slot stands. The first of these that fits is answered, in this order: NotReady (no puppet, not world-ready,
// or the join bracket open), Lying (the guest lies down), Open (a request waits), Passed (the hold they have now let
// one run out), Free.
enum class State : uint8_t { Free, Open, Passed, Lying, NotReady };

// How a request ended: the thing fell; 3 s ran out; 3 s ran out with the guest seen lying; the guest left; the asking
// creature is gone; the session, or its last guest, is gone.
enum class End : uint8_t { Fell, RanOut, Lay, Left, CreatureGone, SessionEnded };

// Called once for each request Ask opened, after the slot is free again: an Ask from inside is allowed. `creature` is
// null where it is gone, and always on CreatureGone. `prop` is what fell, on Fell alone, and null if it was destroyed
// since its birth.
using OnEnd = void (*)(void* creature, uint8_t slot, End end, void* prop);

// The subscriptions to the drops' births and the creatures' ends, once per process; called every pump tick.
// Game thread.
void Install(coop::net::Session* session);

// Where `slot` stands now. Game thread.
State StateOf(uint8_t slot);

// Ask the guest of `slot` to let go, for `creature`. False, and nothing opened, when a request is open for the slot
// or the drop could not be sent. Game thread.
bool Ask(uint8_t slot, void* creature, OnEnd onEnd);

// Host: the requests answered or past their time end. Game thread.
void Tick();

// The slot's request ends as Left, and the hold it let pass is forgotten. Game thread.
void OnPeerLeft(int slot);

// The open requests end as SessionEnded. Game thread.
void OnDisconnect();

}  // namespace coop::let_go_request
