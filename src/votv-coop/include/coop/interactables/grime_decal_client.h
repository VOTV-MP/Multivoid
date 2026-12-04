// coop/interactables/grime_decal_client.h -- a client binds the host's decal elements to the decals of its own world.
//
// The host names every grime decal by an element id (coop/interactables/grime_decal_host) and tells a client each id in a
// DecalBind: the decal's class, its place (the location's float bits), its orientation and how many of its place the host
// holds. The client keeps those elements in a table of its own with no registry row (a registry slot held here would refuse the
// host's reissue of that id to a prop), and an index of the decals it has met and not bound, filled by the scan hub's pass and by
// the spill lane's make and claim. A bind takes the unbound decal at its place turned nearest the host's; where the host holds
// twins at one place, only one turned the same way. An element with no decal yet is PENDING and takes the first suitable decal
// that enters the index. A decal the host ended whose element had no decal yet leaves a debt, paid by the next decal the hub
// first meets at that place. Changes name an element; one for an id never bound, or bound under another generation, is dropped.
// Gameplay layer (principle 7); game thread.

#pragma once

#include "coop/interactables/grime_sync.h"
#include "coop/net/protocol.h"

#include <cstdint>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::grime_decal_client {

// Stores the session pointer. Idempotent. Game thread.
void Install(coop::net::Session* session);

// Every net-pump tick (CLIENT): forgets another world's table, subscribes the end of a bound decal, and asks the hub for a full
// pass as this world is announced.
void Tick();

// A scan-hub pass completed (CLIENT): every decal it found enters the index, by the place the hub's slice read; a full pass also
// drops the ended.
void OnPass(const std::vector<coop::grime_sync::FoundDecal>& found, bool isFull);

// Whether the index already holds `decal`: the hub's slice reads the place of a decal this says no to alone. Game thread.
bool Knows(void* decal);

// The spill lane made a decal for a host word, or found one already here for it: it enters the index.
void OnWordDecal(void* decal);

// Whether an element holds `actor`: the spill lane's claim never takes such a decal for a later word.
bool IsBound(void* actor);

// The live decal bound to element `eid`, or null (unknown, PENDING, or ended).
void* ActorOf(uint16_t eid);

// Divergence from MTA: its client CREATES the element from the add packet the server builds for a joiner
// (reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2723 Packet_EntityAdd, built at
// reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:1438). Here the client already holds its own copy of each save decal,
// so a create would double every one. MTA names the world content a client loaded from its own game data by model and place, not
// by id (the building removals of reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2662-2673, registered at
// reference/mtasa-blue/Server/mods/deathmatch/logic/CBuildingRemovalManager.cpp:28 and sent in the join at
// reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CMapInfoPacket.cpp:343); a bind names it by class, place bits and turn.
//
// The inbox's entries, in the order they arrived (coop/world/decal_inbox, applied by coop/world/spill_sync): a bind, a change, the
// drain-done.
void ApplyBind(const coop::net::DecalBindPayload& bind);
void ApplyChange(const coop::net::GrimeChange& change);
void ApplyDrainDone(const coop::net::DecalDrainDonePayload& done);

// The spill tick numbers the inbox entries it applies: it calls BeginEntry before each, so a make or claim of a word is stamped with
// its entry's number and the drain-done has its own. After its loop it calls SweepTick.
void BeginEntry();

// The sweep (coop/world/spill_sync's tick, after the inbox loop): at the first tick where the host's drain-done is applied and a
// FULL scan pass that began after this client's world was announced (with grime_client_index_late: after the hold lifted) has
// completed, every decal this copy holds that no element took, and that the host cannot have kept, is destroyed: a candidate is
// a decal the hub added to the index, or one a word made or claimed ahead of the drain-done. Nothing is destroyed, and it is said
// once, when the drain is incomplete (decals the host could not mint, a grime message dropped at the door, rows applied not the rows
// sent, a waiting element or debt dropped past the bound) or when more than half of the drain's rows still wait for a decal (the
// bind key is broken). Its one line says the rows, the elements still waiting, the candidates and the destroys. Once per world.
//
// Divergence from MTA, whose server NAMES what a joiner is to take away: its building removals travel in the join
// (reference/mtasa-blue/Server/mods/deathmatch/logic/packets/CMapInfoPacket.cpp:343-352)
// and are read at reference/mtasa-blue/Client/mods/deathmatch/logic/CPacketHandler.cpp:2662-2673,
// and can be restored (reference/mtasa-blue/Client/game_sa/CBuildingRemovalSA.cpp:169).
// A joiner here may load a save older than the host's ends, which the host never saw and cannot name; MTA's clients share the game
// data. This destroy is one-shot and has no restore: the no-sweep conditions and the valve are its only guard.
void SweepTick();

// DEV-DRILL ONLY (the join arms): how the sweep ended. Swept: it ran its destroy. Off: the row grime_sweep_off held it. Unmeasured:
// the drain could not be counted whole (decals the host could not mint, a grime message dropped, a bound passed): nothing says what
// the host holds. Mismatch: the drain arrived and does not fit this copy (rows applied are not the rows sent, or most rows found no
// decal).
enum class SweepEnd : uint8_t { Swept, Off, Unmeasured, Mismatch };

// DEV-DRILL ONLY (the join arms): whether the sweep has run in this world, with the candidates and the destroys its line said and
// how it ended. Game thread.
bool SweepDone(uint32_t& candidates, uint32_t& destroyed, SweepEnd& end);

// DEV-DRILL ONLY: a hook called where `grime: sweep armed` is said (the world is announced and the sweep's premise pass asked),
// once per world, on the game thread; registered after the arming it is called at once. A drill sends its marker from it.
using ArmedHook = void (*)();
void SetArmedHook(ArmedHook hook);

// DEV-DRILL ONLY: whether the host's DecalDrainDone has been applied in this world, and the scan passes begun when it was: a pass
// that began after it has a larger number (grime_sync::CompletedPassBegin). Game thread.
bool DrainDoneApplied(uint32_t& passBeginSeq);

// A lowering verb took `decal` to `process` on this copy: when an element holds it and the value fell, the host is asked. A decal
// no element holds is lowered here and asked of no one.
void OnLocalFall(void* decal, float process);

// A grime message was dropped at the door (the decal inbox was full): the lane says it has diverged, once per world. `afterDrainDone`:
// the inbox already held the drain-done when it came, so it is a live message and the drain is not damaged by it.
void OnInboxDrop(bool afterDrainDone);

}  // namespace coop::grime_decal_client
