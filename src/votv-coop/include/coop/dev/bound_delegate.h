// coop/dev/bound_delegate.h -- [dev] a widget's dynamic delegate bound to (an object, a function name) by writing the
// delegate's own array, and written back. What a measurement of a bound delegate shares (pause_menu_probe's M5 and
// native_click_probe): the entry, the append into the engine's array or into a buffer we own, the restore.
//
// The state is one list for the process: the pause-menu probe's M5 and the click probe must not run in one process.
//
// A multicast delegate is {FScriptDelegate* data, int32 num, int32 max}; an FScriptDelegate a weak object pointer
// (slot index, slot serial) and the function's FName. Game thread only.

#pragma once

#include "ue_wrap/core/reflection.h"

#include <cstddef>
#include <cstdint>

namespace coop::dev::bound_delegate {

struct ScriptDelegate {
    int32_t objectIndex;
    int32_t objectSerial;
    ue_wrap::reflection::FName functionName;
};
struct MulticastDelegate {
    ScriptDelegate* data;
    int32_t num;
    int32_t max;
};

// The delegate entry binding `widget` to the function named `fnName`.
ScriptDelegate EntryFor(void* widget, const ue_wrap::reflection::FName& fnName);

// Sizes the buffer BindOne takes a delegate with no array from: `entries` slots, reserved once and never grown, since
// the delegates point into it. Call with nothing bound.
void Reserve(size_t entries);

// Appends `entry` to the multicast delegate at `widget` + `off`: into the engine's array when it has room, else into
// the buffer when the delegate holds nothing. The original three words are kept for Restore. False when neither fits
// (counted in SlotsLost).
bool BindOne(void* widget, int32_t off, const ScriptDelegate& entry);

// Every delegate BindOne changed, written back; the buffer emptied.
void Restore();

// The saved list dropped WITHOUT writing it back: for a widget whose screen was rebuilt, where the saved addresses are no
// longer ours to write. The buffer keeps its entries (a delegate of the dead widget may still point into it) until the next
// Reserve.
void Forget();

// How many delegates BindOne has saved since the last Restore, and how many it had no room for (ever).
size_t Bound();
int    SlotsLost();

}  // namespace coop::dev::bound_delegate
