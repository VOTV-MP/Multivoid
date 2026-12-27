// coop/creatures/npc_mirror_brain.h -- a creature mirror's Blueprint makes only what its family's row lets run.
// A mirror is the creature's whole Blueprint running on a client: every body its BeginPlay armed (timers, delay resumes,
// overlap and montage delegates, move callbacks) fires on the client's clock and acts there. The host's copy decides;
// the pose stream moves the mirror. So a mirror of a parked class has its event graph refused entry by entry but the few
// its family's row lists; the row's presentation (mesh parent, animation instance, setUp) shows what BeginPlay would.
//   - FAMILIES (by class name, IsParkedClass; rows in npc_mirror_families.cpp): the zombie, the fossilhound, the eight
//     coloured wisps (only what a viewer sees runs), the Geom Octa (its twelve decisions refused, relayed by
//     coop/creatures/geom_octa_sync), the Krampus, the Duende, the goreSlither, the antibreather, the following Ariral,
//     the kerfur Omega (coop/creatures/npc_mirror_omega), each with the classes below it, the night eyes' copies
//     (coop/creatures/owner_entity_sync) and the murder kerfur, a prop (coop/creatures/family_prop); others keep hits.
//   - THE MARK: set when a mirror is born, or when a client's own save-loaded twin is bound; a client's own creature
//     is never marked and runs whole. It is the actor's slot and serial, so a recycled address is never a mirror.
//   - THE WATCHES: a script-gate name watch per class that owns an event graph, before the body and after it.
//   - THE END: the death seam's end of an Npc mirror removes its mark after the engine's own, so ReceiveDestroyed is
//     still refused; an eye's copy's lane and family_prop remove theirs (no Npc element). Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace coop::element {
class Element;
}  // namespace coop::element

namespace coop::npc_mirror_brain {

// Precedent. MTA patches an engine function to return where it wants an effect gone, unconditionally
// (reference/mtasa-blue/Client/multiplayer_sa/CMultiplayerSA.cpp:854-858), and gates a copy's own decisions on
// IsSyncing() or IsLocalPlayer() (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientPed.cpp:6546, :6756). Here
// the gate is per mirror, by mark. MTA also locks a copy's output: the syncer's report locks its health
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPedSync.cpp:236-252) and the damage handler restores it
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientGame.cpp:4509). The output lock does not reach a
// creature's Blueprint, which also writes world state and saves, so the body is refused at its entry. The Octa is the
// other half of the precedent: MTA's remote ped is driven by relayed sync state while the game animates it
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPedSync.cpp:236-252, CClientPed.cpp:6546). It keeps its brain
// because every live piece is presentation or the continuation of a relayed decision, and its output lock is the
// explosion lane's dissolve of its laser's blast, not a Blueprint refusal.
//
// Mark `actor`, a mirror of a creature, before its BeginPlay can run. A full table drops the marks whose slot no
// longer holds their serial first; a mirror still unmarkable is said, and its Blueprint runs. Game thread.
void MarkMirror(void* actor);

// Is `obj`, a live object, a marked mirror? One probe of the table. Game thread.
bool IsMarkedMirror(void* obj);

// Remove the mark of the slot `index` that holds `serial`; a slot with another serial is left alone.
void UnmarkMirror(int32_t index, int32_t serial);

// [dev], for a drill: whether the slot `index` that holds `serial` is still marked. Reads the table alone, so it answers
// for an actor that has ended. Game thread.
bool MarkStands(int32_t index, int32_t serial);

// Is `cls`, or a class above it, one of the parked families? Walks the class chain against the families' class
// names, by FName index. Game thread.
bool IsParkedClass(void* cls);

// Is `el` an element of a creature: an Npc, or a Prop whose class has a parked row (a family on the prop lanes)? A
// prop's actor is read while its slot still names it, so a dying one still answers. Game thread.
bool CarriesFamily(const coop::element::Element& el);

// A mirror of any family has been begun and not finished (or a twin is being bound): mark it when its class is
// parked, and say, once per class, when a watch its BeginPlay passes through is not live. The families' class names
// are resolved first; until they are, no class can be told as parked, so the mirror is left unmarked, its Blueprint
// runs (fail open), and that is said once per class. Game thread.
void PrepareBirth(void* actor);

// How a mirror came to be: spawned by the client for the host's creature, whose BeginPlay the graph watches refused;
// or adopted, a twin the client's own save loaded, whose BeginPlay ran whole as the client's own creature.
enum class Origin : uint8_t { Spawned, Adopted };

// After the mirror is installed: the presentation its class's BeginPlay set up and the refused graph no longer
// does. On an adopted twin it is run again (the mesh and the animation instance are written the same); only the hound's
// per-viewer loop is not kicked a second time, since its own BeginPlay started it. A no-op for an actor that is not a
// marked mirror. A family with nothing to set up (the Octa, whose BeginPlay ran, and every coloured wisp but the fire
// one) is said as `presentation none`. Game thread.
void SetUpPresentation(void* actor, Origin origin);

// Before the client destroys a mirror: its row's end, for what the refused ReceiveDestroyed would have ended. A no-op
// for an actor that is not a marked mirror and for a row with none. Game thread.
void EndPresentation(void* actor);

// [dev], for the drill alone: how many times SetUpPresentation left the hound's per-viewer kick out for an adopted
// twin, whose own BeginPlay ran it (counted each time).
uint32_t AdoptedKickSkips();

// [dev], for a drill: on a client, the graph runs refused on mirrors since the session began, and the mirrors set up,
// for the family whose row names the class `className` (a child class is its parent's row). Game thread.
uint32_t RefusedRuns(const wchar_t* className);
uint32_t RefusedEntry(const wchar_t* className, int32_t entry);  // of those, the runs of one entry
uint32_t SetUps(const wchar_t* className);

// Register the watches and subscribe to the death seam, each once per process. Called every pump tick by the
// install fanout, which is also the retry until each piece latches. Game thread.
void Install();

// Teardown: say what the watches refused, drop every mark.
void OnDisconnect();

// One listener, told of each entry the graph watches refuse, with the mirror it was refused on: for a lane whose
// replay ends at a refused entry. It runs before the body it was refused would have, so it only records or posts.
// Game thread.
using RefusedListener = void (*)(void* mirror, int32_t entry);
void SetRefusedListener(RefusedListener listener);

// The host's side of the same table: what a copy is not allowed to run is what the host shows to the others. With the
// show marks on, every graph run of a host creature of a parked family carries HostRunBit in its scope word, and
// HostShownBit too when the copy does not play it: an entry neither allowed nor replayed, or an allowed one run inside
// such a run of the same creature. A show made while script_gate::FindMarkedScope(creature, HostRunBit) finds
// HostShownBit is one the others do not see. False when the gate has no scope bit left. Nothing is refused on the host.
// The marks are on while some user has them on: each turns them on once and off once. Game thread.
bool SetShowMarks(bool on);
uintptr_t HostRunBit();
uintptr_t HostShownBit();

// Where an entry of a host creature's graph stands in its family's row.
enum class Listing : uint8_t { Unlisted, Allowed, Replayed };

// One listener, told of each marked graph run before its body: the creature, its entry, the gate's nesting depth of the
// run, where the row puts the entry and whether the run carries HostShownBit. It only records. Game thread.
using HostRunListener = void (*)(void* creature, int32_t entry, int depth, Listing listing, bool shown);
void SetHostRunListener(HostRunListener listener);

// The show lane's two calls around each marked run: `begin` as HostRunListener's, `end` after its body, with the
// same depth. A run whose body a fault ends has no `end`. Both record or send, and cancel nothing. Game thread.
using HostRunEndListener = void (*)(void* creature, int depth);
void SetShowRunListeners(HostRunListener begin, HostRunEndListener end);

// A creature with no element yet is marked as a host one while its birth waits to be enrolled. Game thread.
using BirthWaitsFn = bool (*)(void* actor);
void SetBirthWaits(BirthWaitsFn fn);

// A one-shot pass for a lane's own replay into a marked mirror: for the life of the object, each of `entries` of
// `actor`'s event graph that its family's row names replayed runs ONCE, the first time it is entered on this thread,
// and is then consumed; an entry the row does not name is said and stays refused. The lane arms it around one
// synchronous reflected call and it ends with that call, so nothing outlives it; an entry the replay did not reach is
// simply never run. Thread-local; at most one is open, and a second is inert (said). An entry run by a pass records the frame (the graph call's locals) it ran with, for a post hook that
// must tell this replay's own reads from a natural call's. Precedent: piramid_sync's thread-local allow slot. Game
// thread.
class ScopedEntryPass {
public:
    ScopedEntryPass(void* actor, std::initializer_list<int32_t> entries);
    ~ScopedEntryPass();
    ScopedEntryPass(const ScopedEntryPass&) = delete;
    ScopedEntryPass& operator=(const ScopedEntryPass&) = delete;

    // The frame of the entry the open pass last let run, or null before one has (and with no pass open).
    static const uint8_t* Frame();

private:
    bool owns_ = false;
};

}  // namespace coop::npc_mirror_brain
