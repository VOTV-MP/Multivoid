// coop/player/hand_record_park.h -- what hand_record_sync.cpp (the lane: the wire, the judge, the stored copies) and
// hand_record_park.cpp (a client's newest record waiting on the host: its pacing token, then the classes it names) share.
// Src-local.

#pragma once

#include "coop/player/hand_record_sync.h"

#include <cstdint>
#include <vector>

namespace coop::hand_record_sync::detail {

// --- hand_record_sync.cpp, used by the park ---

// A record's blob: [u8 slot][the record]. True when it decodes whole.
bool Decode(const std::vector<uint8_t>& blob, uint8_t& slot, ue_wrap::save_record::SaveRecord& rec);

// HOST: a client's record refused, counted per sender and logged at the first and each power of two.
void Refuse(uint8_t sender, Refusal why, const wchar_t* cls, const char* detail = "");

// HOST: a client's decoded record against the hand its owner announced and the host applied; stored and sent on when it holds.
void Judge(uint8_t slot, ue_wrap::save_record::SaveRecord&& rec);

// --- hand_record_park.cpp, used by the lane ---

// HOST: `slot`'s newest record, as raw bytes; it replaces the one waiting, and is served at once.
void Park(uint8_t slot, std::vector<uint8_t>&& blob);

// HOST: the parked record of `slot` is served again: decoded once its token is taken, then judged once every class it names loads.
void ServeParked(uint8_t slot);

// Whether `slot` has a record waiting.
bool IsParked(uint8_t slot);

// `slot`'s waiting record goes / its pacing bucket is refilled.
void ClearParked(uint8_t slot);
void ResetPace(uint8_t slot);

// The lane's install: the red arm of the park drill, and the object index's class-loaded listener. Idempotent.
void InstallPark();

}  // namespace coop::hand_record_sync::detail
