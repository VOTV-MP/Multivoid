// coop/interactables/atv_seat_table.h -- the one writer of an ATV entry's seat, syncer and rider, and the list of
// subscribers told when one of them changes. Every write of AtvEntry::seatOccupant, seatSyncer, seatRider,
// seatRiderActor and seatPassenger goes through SetSeat, SetRider or SetPassenger (CI refuses a write anywhere else), so a
// change is announced
// whichever route made it: a judgement, a stamp, an answer, a departure, or the entry's own end (Exit).
// Game thread only. The state is the entries it is given and the subscriber list.

#pragma once

#include "ue_wrap/core/slot_id.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::atv_sync { struct AtvEntry; }

namespace coop::atv_seat_table {

// What one change was. `key` points into the entry and is valid for the call only. `actorIdx` is the object index of
// `actor` as the entry holds it, for a liveness test that never reads the actor's own memory. `riderActorBefore` is the
// riding kerfur's actor the entry held before the call (compared, never dereferenced); null on a client. `kind` is Driver
// unless a passenger row was written; then `seat` (1..3) names the row, `passengerBefore` and `passengerAfter` hold the slot
// it had and has (0xFF = free), and the driver's fields repeat the entry's unchanged values.
enum class Kind : uint8_t { Driver = 0, Passenger = 1 };

// The number of passenger seats an ATV has.
inline constexpr int kPassengerSeats = 3;

struct Change {
    const std::wstring* key;
    void* actor;
    ue_wrap::reflection::SlotId actorIdx;
    uint8_t occupantBefore, occupantAfter, syncerBefore, syncerAfter;
    uint32_t riderBefore, riderAfter;
    void* riderActorBefore;
    const char* why;
    Kind kind = Kind::Driver;
    uint8_t seat = 0;
    uint8_t passengerBefore = 0xFF, passengerAfter = 0xFF;
};

using Subscriber = void (*)(const Change&);

// The cause a stamp names when it is a joiner's snapshot (the block's `adopt` bit): the seat it carries began before this peer
// was here. A subscriber that must tell a snapshot's seat from a live one compares `Change::why` with it (atv_engine).
inline constexpr const char* kWhyAdopt = "adopt";

// Registers a subscriber, called in registration order on every change. Any number; the same pointer twice is ignored
// (true); false only for a null function.
bool OnChange(Subscriber fn);

// Writes the seat and the syncer. `forgetHorn` true drops the memory of the horn's level unconditionally; false only
// when the syncer changed. On a change the host owes a stamp, then every subscriber is called. A subscriber may cause a
// nested change, delivered in full inside the outer one; after its own call a subscriber reads the entry, not the outer
// record.
void SetSeat(coop::atv_sync::AtvEntry& e, uint8_t occupant, uint8_t syncer, const char* why, bool forgetHorn);

// Writes the rider (the riding kerfur's element id, 0 = none; the host also its actor). On a change of the id the host
// owes a stamp, then every subscriber is called.
void SetRider(coop::atv_sync::AtvEntry& e, uint32_t eid, void* actor, const char* why);

// Writes passenger row `seat` (1..3) with the peer slot that sits in it (0xFF = free); any other seat is refused. On a
// change the host owes a stamp, then every subscriber is called with a Change of kind Passenger. The driver's seat, syncer
// and rider are never touched: a rider stays when the driver leaves.
void SetPassenger(coop::atv_sync::AtvEntry& e, uint8_t seat, uint8_t slot, const char* why);

// The entry's end: the seat free, the syncer the host, no rider, and every passenger row free. Run before an entry is
// erased or replaced.
void Exit(coop::atv_sync::AtvEntry& e, const char* why);

// The one free of a rider's seat, whatever ended it: every passenger row `slot` holds on any ATV of the index is cleared
// through SetPassenger. Returns how many; a slot that holds none is a no-op. 0xFF is no slot.
int FreeRider(uint8_t slot, const char* why);

// Whether three passenger rows a block carries are a table a host could hold beside its driver `occupantSlot`: each free
// (0xFF) or a slot below kMaxPeers, no slot twice, and none the driver's. Pure.
bool PassengerRowsValid(const uint8_t (&rows)[kPassengerSeats], uint8_t occupantSlot);

// The un-gated truth table of PassengerRowsValid on pinned rows (atv_seat_rows_selftest.cpp), run on the first call and
// kept: a later call returns the first answer and logs nothing. Pure, any thread; true when every check passed.
bool RunRowsSelftest();

// The three passenger rows of the ATV filed under `key`, by seat 1..3 (0xFF = free). False, and `rows` untouched, when no
// entry stands under the key.
bool PassengerRows(const std::wstring& key, uint8_t (&rows)[kPassengerSeats]);

// Whether any passenger row of `e` holds a rider. A ridden ATV is not carried: the host's judge refuses the takeover, and a
// carry already held is let go.
bool HasRider(const coop::atv_sync::AtvEntry& e);

// Whether `slot` holds a passenger row on any live ATV of the index, not only on one: the test "this player sits nowhere" has
// a passenger half, which the host's judge and a client's copy ask alike.
bool PassengerAnywhere(uint8_t slot);

// The live actor filed under `key` (null when there is none) and its index; looked up at each call.
void* ResolveAtv(const std::wstring& key, ue_wrap::reflection::SlotId& atvIdx);

// The seat transform of seat `seatIndex` of the ATV under `key`: index 0 is the driver's, 1..3 a passenger's place, any other index is false.
bool ResolveSeat(const std::wstring& key, uint8_t seatIndex, void*& atv, ue_wrap::reflection::SlotId& atvIdx, ue_wrap::FVector& loc,
                 ue_wrap::FRotator& rot);

}  // namespace coop::atv_seat_table
