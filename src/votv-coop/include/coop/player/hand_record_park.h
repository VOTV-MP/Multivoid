// coop/player/hand_record_park.h -- where a client's newest hand record waits on the host, held as raw bytes per slot.
//
// The park only HOLDS: it paces a fresh record (the sender's token bucket), keeps one that names a class not loaded here until
// the object index announces a class loaded, and counts what it did. It decodes, judges and refuses nothing and calls
// nothing back: coop/player/hand_record_sync takes a record that is servable, runs it through its checks and judge, and parks
// it again when a class it names is still not loaded. Game thread.
#pragma once

#include <cstdint>
#include <vector>

namespace coop::hand_record_park {

// What the park drill reads (host side, per sender slot): the records that began to wait on a class not loaded here, the
// class-loaded announces that found one waiting, and the serves that left a waiting record parked. A woken record finishes
// on its first serve, so a serve that leaves it parked after an announce is the lane's failure to wake.
struct ParkCounts {
    uint32_t parked = 0;
    uint32_t woken = 0;
    uint32_t idleServes = 0;
};
ParkCounts ParkCountsFor(uint8_t slot);

// `slot`'s newest record as it arrived: it replaces the one waiting, and waits for its pacing token.
void Park(uint8_t slot, std::vector<uint8_t>&& blob);

// The record TakeServable handed over names `cls`, which is not loaded here: it waits for a class to load. Said once per slot
// per class, and not counted again as a record that began to wait when it came back from a wake.
void ParkWaiting(uint8_t slot, std::vector<uint8_t>&& blob, const wchar_t* cls);

// Whether `slot` has a record waiting.
bool IsParked(uint8_t slot);

// The slot's record, when it can be served now: a fresh one once the sender's bucket gives a token, a waiting one once a class
// has loaded. The park forgets the bytes as it hands them over; a serve that finds a waiting record with no class loaded is
// counted idle.
bool TakeServable(uint8_t slot, std::vector<uint8_t>& blob);

// `slot`'s waiting record goes / its pacing bucket is refilled.
void ClearParked(uint8_t slot);
void ResetPace(uint8_t slot);

// The object index's class-loaded listener and the park drill's red arm. Idempotent.
void InstallPark();

}  // namespace coop::hand_record_park
