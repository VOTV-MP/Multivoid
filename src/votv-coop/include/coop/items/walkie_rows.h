// coop/items/walkie_rows.h -- the walkie-talkie's rows in the game's item tables, one for every state it can be in: switched on
// or off with a battery or an accumulator in it, its bay open with either, and empty. The state is the item's name, so the game
// saves it and every lane that carries an item carries it. The class under all of them is the game's prop_scubaTank_C: a held and
// collected item that keeps one number, its `fuel`, in its record, shows it when looked at and does nothing else with it; here that
// number is the charge of what is in the bay, in percent. The shop sells the state with a full battery, switched on.
//
// The rows are added at the first frames of the process on every peer, before a world reads the tables. The meshes and the
// display's materials come from assets/paks/walkie.pak; without it the item wears the row it was copied from. Game thread.

#pragma once

#include "ue_wrap/core/reflection.h"

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace coop::walkie_rows {

inline constexpr const wchar_t* kClass = L"prop_scubaTank_C";
inline constexpr float kFull = 100.f;

enum class Cell : uint8_t { None, Battery, Accumulator };
enum class Look : uint8_t { On, Off, Open };   // with no cell the bay is always open

struct State {
    Cell cell = Cell::None;
    Look look = Look::Open;
    bool operator==(const State& o) const { return cell == o.cell && look == o.look; }
};

// Until the tables have the rows: a table that is not up yet is asked again, a refusal is said once and final.
void Add();
bool Added();

// Every state's row name, as the tables have it, and the state it stands for.
inline constexpr size_t kCount = 7;
const ue_wrap::reflection::FName* Names();
State StateAt(size_t index);

const wchar_t* NameOf(State s);
// False when `name` is no walkie-talkie's.
bool StateOf(std::wstring_view name, State& out);

// The display of a walkie-talkie switched on, its gauge at `charge`: a material for the mesh's slot kDisplaySlot. Null without
// the pak.
inline constexpr int32_t kDisplaySlot = 1;
void* Display(float charge);

// The rows' names and descriptions again, in the language now chosen.
void RewriteTexts();

}  // namespace coop::walkie_rows
