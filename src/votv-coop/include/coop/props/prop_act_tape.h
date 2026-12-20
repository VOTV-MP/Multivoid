// coop/props/prop_act_tape.h -- the office tape's repair, a host verb (family 37 of prop_act's registry, Apply::HostRun).
//
// 0.9.0n prop_officetape_C::playerHandUse_LMB: on the prop the player looks at (its ReceiveTick keeps `prop`), a prop whose
// physicsImpact health is not its damageData health gets it back, the tape's `uses` (32) drops by one, its Audio plays and a tape at
// none is destroyed; a prop at full health shows "The object is fine", no prop "No prop". A prop's health is the host's (the PropHealth
// aspect, coop/props/prop_act_health), so a client's tape on a shared prop writes nothing on its copy: its left click is cancelled
// and asked of the host ({the prop's element id}). The host judges the reach and the held class (the hand lane), reads the prop's
// health, and on a repair writes the full figure, marks the prop for the health aspect's drain and counts one use off the hold
// (coop/player/hand_spend: keyed by the holder's slot and hold generation, seeded with the class's own `uses` at the hold). Its
// answer carries the outcome and the uses left (PropActReplyPayload::detail, ::count): 0 repaired, 1 the object is fine, 2 no prop,
// 3 out of uses. The asker writes its tape's `uses` to the count, plays the tape's own Audio and the game's own "Uses left" message
// on a repair, destroys its tape at none when it is still the hand item, and shows the game's own hint for 1 and 2. The host's own
// tape runs the game's body on its own tape; its health write is marked by the aspect's watch. The repair's sound is the repairer's
// alone. Game thread.

#pragma once

#include <cstdint>

namespace coop::prop_act_tape {

// The outcomes of the answer's `detail` byte.
inline constexpr uint8_t kRepaired = 0, kFine = 1, kNoProp = 2, kOutOfUses = 3;

// What this peer has done this session, which the [dev] tape drill reads for its events.
struct Counts {
    uint32_t asked = 0;          // CLIENT: a left click cancelled and asked of the host
    uint32_t ranAlone = 0;       // CLIENT: the drill's red let the game's body run on the copy, unasked
    uint32_t replies = 0;        // CLIENT: the host's answers to this client's asks (the granted ones carry the bytes)
    uint32_t lastEid = 0;        // CLIENT: the prop the last answer was for
    uint8_t lastDetail = 0;      // CLIENT: the outcome the last answer carried
    uint8_t lastCount = 0;       // CLIENT: the uses it said were left
    uint32_t hintsTold = 0;      // CLIENT: the game's own hint told to the hint feed for an outcome of 1 or 2
    uint32_t sounds = 0;         // CLIENT: the tape's own Audio played for a repair
    uint32_t usesWritten = 0;    // CLIENT: the tape's `uses` written to the host's count
    uint32_t destroyed = 0;      // CLIENT: the tape destroyed at none
    uint32_t destroySkipped = 0; // CLIENT: a tape at none that was no longer the hand item, left alone
    uint32_t hostRepaired = 0;   // HOST: the repairs it ran for a client
    uint32_t hostFine = 0;       // HOST: the asks that found the prop at full health
    uint32_t hostNoProp = 0;     // HOST: the asks that found no prop with a health to read
    uint32_t hostOutOfUses = 0;  // HOST: the asks past the hold's uses
};
Counts Read();

namespace dev {   // called only from src/coop/dev/ (the tape drill); compiled always, inert unless called
// HOST: the uses a hold is seeded with, in place of the class's own (32); 0 puts the class's own back.
void SetUsesTotal(uint32_t total);
}  // namespace dev

}  // namespace coop::prop_act_tape
