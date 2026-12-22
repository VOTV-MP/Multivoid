// coop/interactables/atv_authority_detail.h -- the host's judgement helpers that two translation units share: atv_authority.cpp,
// which judges a driver's sit, leave and takeover, and atv_passenger_judge.cpp, which judges a passenger's. One definition
// each, in atv_authority.cpp. Nothing outside coop/interactables/ includes this. Game thread only.

#pragma once

#include "coop/net/protocol.h"   // AtvRefusal, WireKey

#include <cstdint>

namespace coop::net { class Session; struct AtvAnswerPayload; }
namespace coop::atv_sync { struct AtvEntry; }

namespace coop::atv_authority::detail {

// An empty driver seat in the table and in an answer.
inline constexpr uint8_t kNoSeat = 0xFF;

// The verdict as its asker reads it, with the seat and the syncer the host now holds for that ATV (0xFF and 0 without one).
// `passengerSeat` is 0 for a driver request; for a passenger request it is the seat asked or granted (1..3), and every
// answer to one carries it. An accept is counted, a refusal counted by its reason. Sends nothing.
coop::net::AtvAnswerPayload Verdict(uint8_t slot, const coop::net::WireKey& key, uint8_t seq, coop::net::AtvRefusal why,
                                    const coop::atv_sync::AtvEntry* e, uint8_t passengerSeat = 0);

// The verdict, sent to the client that asked.
void Answer(coop::net::Session& s, uint8_t slot, const coop::net::WireKey& key, uint8_t seq, coop::net::AtvRefusal why,
            const coop::atv_sync::AtvEntry* e, uint8_t passengerSeat = 0);

// The tests every request meets first: the sender's world is ready, the request is well formed, the ATV is live. Null
// when it was refused (and answered with `passengerSeat`, but for a sender whose world is not ready).
coop::atv_sync::AtvEntry* Common(coop::net::Session& s, uint8_t slot, const coop::net::WireKey& wk, uint8_t seq,
                                 bool illFormed, uint8_t passengerSeat = 0);

// The sender's puppet is alive (SenderDead, NoBody otherwise; Admitted when it is). For the host's own player, slot 0, which has
// no puppet: its own pawn's health.
coop::net::AtvRefusal LifeTest(uint8_t slot);

// The sender's puppet within reach of the ATV's actor (OutOfReach, NoBody, NoTarget; Admitted when it is). For the host's own
// player, slot 0: its own pawn, with no allowance for a stale pose.
coop::net::AtvRefusal ReachTest(coop::net::Session& s, uint8_t slot, void* actor);

// One token of the sender's seat bucket, the pace its driver sits share with its passenger requests.
bool TakeSeatToken(uint8_t slot, uint64_t nowMs);

// Whether `slot` sits anywhere in the index: a driver seat or a passenger row of a live ATV.
bool SeatedAnywhere(uint8_t slot);

}  // namespace coop::atv_authority::detail
