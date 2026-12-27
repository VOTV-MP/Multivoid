// coop/world/ambient_births.h -- the births and deaths of the ambient actors, named once for every lane that needs them.
//
// The walking tree, the sus hole, the beehive branch, the wasp nest, the picnic's warp arrow, the black fog and the
// murder kerfur's grave are each made and unmade by the engine. A birth is announced by the object index's listener
// list, a death by the death seam (coop/element/death_seam), which hears the actor's end of play: the object index
// announces only the free, at the next collection. One listener and seven class subscriptions recognise the seven
// classes and keep one ordered queue of (object, slot, birth or death, class); the creature lane, the fixture lane and
// the fog lane drain their classes in their own ticks, so none scans the world for what the engine says.
//
// The callbacks only queue. A birth is handed over once its object reads (a class default object and an object still loading
// are held back), a death by the object's slot alone. An object that stood when the session began is seeded as a birth at
// Install, and so are those of a class that first answers to its name after Install (they were born in the tick it loaded,
// before it could be recognised); the engine may announce one again, so a consumer keys by object and takes a birth of one it
// holds as a repeat. A death comes at the end of play, with the object still standing: a consumer compares its object and
// slot to what it holds and does not read through a death's object, which the next collection frees.

#pragma once

#include "coop/session/disconnect_edge.h"
#include "ue_wrap/core/slot_id.h"

#include <cstdint>
#include <vector>

namespace coop::ambient_births {

// walkingTree_C, susDirtHole_C, beehiveBranch_C, prop_waspnest_bee_C, arirShipVanishing_C, blackFog_C,
// murderKerfuroDig_C
enum class Class : uint8_t { Tree, Hole, Branch, Nest, Ship, BlackFog, Grave };
enum class Kind : uint8_t { Birth, Death };

using Mask = uint8_t;
constexpr Mask Bit(Class c) { return static_cast<Mask>(1u << static_cast<unsigned>(c)); }

struct Event {
    void*   obj;    // a death's object may be freed: compare it, never read through it
    ue_wrap::reflection::SlotId index;  // its slot in the object array
    Kind    kind;
    Class   cls;
};

// Session start: begin recording and seed what stands now. Game thread. Idempotent for a session already begun.
void Install();

// Append the ready events of the classes in `mask` to `out`, in the order they happened, and remove them from the
// queue. Call it every tick, on either role: an event nobody takes waits, up to the queue's cap. Game thread.
void Drain(Mask mask, std::vector<Event>& out);

// The session ended: recording stops and both queues clear. On LastPeerLeft (a host whose last client left) the recording
// and the queues stay, so no death is lost, and every standing instance is announced again at the next Install for the lanes
// that dropped what they tracked.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::ambient_births
