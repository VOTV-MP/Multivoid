// coop/element/death_seam.h -- an element's end of play, announced once, at the engine's own moment.
//
// A lane that syncs an actor has to learn when that actor stops existing: a prop broken or sold, a pile
// emptied, an NPC killed, a pinecone's lifespan run out. Sixteen death-watches learned it by polling its
// liveness, two of them behind a camera-distance proxy, beside patches on single destroy routes: a poll
// hears a death late, or never where a pass erased the entry first or the proxy judged it far, and a
// patch misses the routes it does not watch. The engine ends every actor's play in one function,
// AActor::EndPlay, for a destroy of any kind and for a stream-out (ue_wrap::actor_end_play); this module
// makes that one announcement per element. The sink, inside EndPlay, records which element ended and
// why, and does nothing else: a destroy or a spawn there would run inside the engine's own. The drain,
// on the game thread outside it, hands each record to the handlers subscribed for the element's type.
// MTA's shape is its element deleter: one announcement, the consumers subscribed, the free at one
// controlled point (reference/mtasa-blue/Client/mods/deathmatch/logic/CElementDeleter.cpp:22-50). A
// level transition and the quit are not announced, and an end recorded in another world than the one
// the drain runs in is dropped there (ue_wrap::world_identity). Coop layer; game thread.

#pragma once

#include "coop/element/element.h"

#include <cstddef>
#include <cstdint>

namespace coop::element::death_seam {

// `actor` is the actor's identity: by the drain it has ended its play and may be marked for death, so
// it is read only while its slot still names it, `actorIndex` and `actorSerial` (the slot's serial at
// the end, 0 when none was ever drawn) being what a handler checks that by.
struct Death {
    ElementId   eid;
    ElementType type;
    bool        mirror;       // the element mirrors an entity another peer owns
    bool        streamedOut;  // its level was streamed out: the entity itself may come back
    void*       actor;
    int32_t     actorIndex;
    int32_t     actorSerial;
};

// Called from the drain, game thread, once per element end, in the order the engine ended them; a
// drain hands out its element ends before its class ends.
using Handler = void (*)(const Death& death);

// Subscribe `handler` to the ends of elements of `type`. Idempotent per pair; false only for a null
// handler. Game thread.
bool Subscribe(ElementType type, Handler handler);

// A lane that follows actors by their class rather than as elements -- a keyed channel's decals, its
// piles -- hears their ends by class: an actor whose class, or a class above it, is named `className`,
// compared by name, so a class a world change reloads at a new address still matches.
struct ActorEnd {
    void*   actor;        // as in Death
    int32_t actorIndex;
    int32_t actorSerial;
    bool    streamedOut;  // its level was streamed out: the actor itself may come back
    uint64_t note;        // what the subscription's reader read of the actor at its end; 0 with no reader
};
using ClassHandler = void (*)(const ActorEnd& end);

// What a lane must know of the actor that only the actor still standing can say. It runs in the sink, inside the
// engine's EndPlay: it reads the actor's memory and does nothing else -- no engine call, no name or class resolve,
// no allocation, no lock. The value reaches the handler as ActorEnd::note.
using ClassReader = uint64_t (*)(void* actor);

// Subscribe `handler` to the ends of actors of the class named `className` and its subclasses, `reader` (or
// none) noting each at its end. The name resolves through the engine on the game thread; false while it does not
// resolve yet (ask again) or for a null handler. Idempotent per name and handler. Game thread.
bool SubscribeClass(const wchar_t* className, ClassHandler handler, ClassReader reader = nullptr);

// Add the sink to actor_end_play. Idempotent; false when the seam did not install. Game thread.
bool Install();

// Ends are recorded only while a holder has the seam, as the script gate is held: the session takes it
// while it runs and gives it back when it stops, which drops what was recorded and not handed out, so a
// solo stretch between sessions leaves nothing for the next one. A host whose last peer leaves keeps the
// hold (its session lives on): the teardown hands out what was recorded first (Drain, so each lane sees every
// death of its session before it resets) and then drops what its own destroys recorded (DropRecorded).
// Counted; game thread.
void Acquire(const char* who);
void Release(const char* who);

// Drop what was recorded and not handed out, and say how many. Game thread.
size_t DropRecorded();

// [dev] How many ends of elements of `type` wait for the next drain. Game thread.
size_t Queued(ElementType type);

// Hand the recorded ends to their handlers. The pump, game thread, outside any engine destroy. Both
// queues are taken before any handler runs: an actor a handler ends is recorded for the next drain, and
// a handler that faults costs its own batch, which is never handed out twice.
void Drain();

}  // namespace coop::element::death_seam
