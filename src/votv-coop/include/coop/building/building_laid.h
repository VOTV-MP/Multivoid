// coop/building/building_laid.h -- the laid pieces of the building family: what each takes beyond its own loadData.
//
// A rug on the floor (rug_C, rug_c_C the custom one) is what a held rug's put leaves; a sticker (sticker_C) is what a sticker
// sheet's press leaves on what it hit, its record naming the key of that actor (names[0]); a string of Christmas lights
// (xmaslight_C) is what a held spool lays point by point until its finish (`fin`), its record carrying the points; a faucet
// (faucet_C) is what a faucet kit leaves above water, its tap and hose tie the appliance and hose lanes' own; a candle
// (candle_C) is what a held candle's put leaves standing. Each is an actor_save_C the host's record rebuilds on a client copy
// (building_apply); this module holds the per-kind steps around that load. Game thread.

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <string>

namespace coop::building_laid {

enum class Kind : uint8_t { None, Rug, Sticker, Lights, Faucet, Candle };

// The kind of a family class name (without regard to case); None for a wall, poster or nail.
Kind KindOfName(const std::wstring& cls);

// What the copy keeps across its loadData, read before it.
struct Kept {
    bool skip = false;      // a finished string of lights: its load would lay every point again
    bool tap = false;       // a faucet's tap and hose key, which its load would take from a record that does not carry them
    bool keyed = false;
    uint64_t hoseKey = 0;   // an FName
};

// Before the copy's loadData: what it keeps, and whether the load is skipped.
Kept Before(void* actor, Kind kind);

// After it: a rug painted again (setSkin), a sticker stuck to the actor its key names, a faucet's tap and hose key put back.
void After(void* actor, Kind kind, const ue_wrap::save_record::SaveRecord& rec, const Kept& kept);

// HOST: a laid piece born with no save key is given one by its own getData, as the game's save gives it, so it can be enrolled.
void KeyIfNone(void* actor);

// [dev] HOST: the laid pieces drill's red, building_laid_family_off: a laid piece's birth and join op are not sent.
bool Silenced(const std::wstring& cls);

// HOST: whether a born piece is not ready to be told: a string of lights still being laid is its layer's until its finish.
bool Unfinished(void* actor);

}  // namespace coop::building_laid
