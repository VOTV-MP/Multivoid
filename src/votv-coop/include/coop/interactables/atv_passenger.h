// coop/interactables/atv_passenger.h -- the local rider: this machine's player taking one of an ATV's three passenger seats while
// another player drives it. The game has no passenger seat, so a player asks the host (AtvSeat, seat 1..3), and only on the
// accept does it spawn a client-local sit box attached to its copy of the ATV at the seat's place and sit on it with the game's
// own chair sit (ue_wrap/devices/atv_passenger_seat.h). The host's table (atv_passenger_judge.h) owns the row; every other peer
// shows the body from the row the host stamps. One record per machine: {ATV key, seat, request seq, idle | asked | seated}.
//
// MTA's client sends its entry request (reference/mtasa-blue/Client/mods/deathmatch/logic/CClientPed.cpp:6722-6729) and starts
// the ped's enter only on the server's confirm (Client CPacketHandler.cpp:1744-1770); ours is the same order, and the more
// needed, because the game's sit moves the player and cannot be withdrawn silently. Game thread only.

#pragma once

#include "coop/session/disconnect_edge.h"

#include <cstdint>
#include <string>

namespace ue_wrap { struct FVector; }
namespace coop::net { class Session; struct AtvAnswerPayload; }

namespace coop::atv_passenger {

// The session this machine's requests go through. Called at the session's start.
void Install(coop::net::Session* session);

// The use key was pressed at an ATV, this player's own or any other, driven or empty. True when this machine's player is a rider
// -- seated in a passenger seat, or waiting for the answer to its request -- and the caller consumes the press with no request:
// the game's native chain would run the driver's sit, which neither ends the game's own sit nor announces a leave, on a player
// that already sits. A rider who wants to drive leaves first, with the dismount key. False for a player that rides nothing.
bool IsRiderPress();

// The use key was pressed at `atv`, which another player drives (device_occupancy's deny branch). True when a request was made
// for a free seat; the caller consumes the press. A client sends it to the host; the host's own player has the same tests and
// the same table write judged in-process, with its slot, and the answer is read inside the call. A press the game's own sit
// is certain to refuse on this copy (the ATV past 200 cm/s or tipped), and a press by a player whose pawn sits or hangs on
// something already, is consumed too, with a "Cannot sit" refusal line and no request. False when the deny stands: the vehicle
// has no passenger seats (the witch broom), this machine has no session, the ATV is not indexed, this player already holds a
// passenger row on any ATV, or the copy shows no free seat. The seat asked is the free one on this copy nearest the player's pawn.
bool TryBoard(void* atv);

// [dev] The seat the next press at an ATV asks for (1..3; 0 or any other value: the nearest free one, what a player gets), even
// when this copy shows it taken. The seat drill sets it from its own thread before each step, so no client needs its own config.
void SetAskForDrill(uint8_t seat);

// The host's answer to a passenger request (passengerSeat names it, 1..3; the host's own player hands its verdict here itself). An answer
// to the record's own request seats the player on the accept and drops the record on a refusal; an accept that no record wants
// is given back with a leave, so the host's row never outlives the body.
void OnAnswer(const coop::net::AtvAnswerPayload& a);

// This machine's player gives up its seat (or withdraws its request): a seated one tells the host, stands up through the game's
// own unsit and puts the sit box and the capsule back; with nothing held it does nothing. A teleport calls it first. The other
// ends of a seat are read inside this module: the game's own unsit (the get-off key, a ragdoll), the player's death, the row
// cleared on this machine (the host's stamp or the ATV's end, or this machine's own index pruning the ATV, which also tells
// the host), a record of a world that is gone, and the killer wisp's hold ending, which a stand waits for, since the game's
// `unsit` returns at once while the player is held. Every one of them stands the player up through the same one function. A
// seat also ends with the game's own `sit` moving the player elsewhere: the row is given back and nothing is unsat.
void Leave(const char* why);

// The ATV under `key` crashed or exploded (coop/interactables/atv_crash): this machine's player, when it is seated there, takes
// the game's own `punch` its driver takes, `vel` (cm/s) on the body and the head. The ragdoll ends the seat through the game's
// `unsit`, so the host is told as for any other end. Nothing for a player that is not seated on that ATV.
void Throw(const std::wstring& key, const ue_wrap::FVector& vel);

// CLIENT, every tick: a leave the transport refused is sent again. One test while none is owed.
void Tick();

// SessionEnd: a seated player is stood up and the record, the sit box and the capsule are put back. On LastPeerLeft (a host
// whose last client left) the host's own rider keeps its seat and its record; a leaver's row goes at its slot's departure.
void OnDisconnect(coop::subsystems::DisconnectEdge edge);

}  // namespace coop::atv_passenger
