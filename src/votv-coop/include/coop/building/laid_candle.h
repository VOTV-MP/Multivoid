// coop/building/laid_candle.h -- the laid candle (candle_C), a building piece a guest lays from its hand and any flame lights.
//
// The game's click with a prop_candle in the hand spawns a candle_C at the player's look, stands it on the surface met, attaches
// it to the thing met and ends the item. The lay itself runs on the host (coop/building/roll_act, which asks and judges); this
// file holds what is the candle's own: the place a look gives it, its model, the host's spawn, its burn time and its flame.
// Game thread.

#pragma once

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/hit_result.h"

#include <cstdint>

namespace coop::laid_candle {

inline constexpr const wchar_t* kPieceClass = L"candle_C";
inline constexpr const wchar_t* kItemClass = L"prop_candle_C";
inline constexpr uint8_t kModels = 6;  // the candle shapes its init knows; the item's right click goes round them

// Whether `actor` is a laid candle with a Building row: the host's own, or a client's copy of one.
bool IsPiece(void* actor);

// The seconds a laid candle still burns; 0 when it is out or does not read.
float TimeOf(void* actor);

// The game's own `upd`: the flame shown or hidden by the time, and the tick with it. A load writes the time alone, and the tick
// of a candle that is out is off, so a copy that was out would stay dark.
void ShowFlame(void* actor);

// Where the game's click lays a candle for `player` looking at `hit`: location, then pitch, yaw, roll. False when the player's
// facing or the hit does not read.
bool PlaceOf(void* player, const ue_wrap::hit_result::Hit& hit, float (&place)[6]);

// The model of a held or laid candle; false when it does not read or is none the game knows.
bool ModelOf(void* actor, uint8_t& model);

// HOST: whether something stands right under a candle at the place, as its look met it; the players' bodies and `item` do not
// count.
bool Carried(void* item, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot);

// HOST: a candle of `model` laid at the place and attached to what carries it, then `item` ended. Null when it could not be
// laid, the item left as it was.
void* Lay(void* item, const ue_wrap::FVector& at, const ue_wrap::FRotator& rot, uint8_t model);

}  // namespace coop::laid_candle
