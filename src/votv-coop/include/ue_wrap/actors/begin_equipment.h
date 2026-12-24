// ue_wrap/actors/begin_equipment.h -- give the LOCAL player a New-Game equipment item via the
// game's OWN equip path. Wraps the exact two UFunctions the gamemode's begin-equipment loop chains
// (ExecuteUbergraph_mainGamemode): <prop>.getData(Fstruct_save&) -> mainGamemode_C.AddEquipment(
// Fstruct_save, bool&). Doing it through AddEquipment means canonical placement (the game decides
// inventory vs worn slot) + a FRESH engine-assigned item key -- no hand-built record, no host
// dependence. Principle-7 engine-wrapper layer: pure UFunction thunks, no coop/gameplay state.

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <string>

namespace ue_wrap::begin_equipment {

// Give the local player one item of `className` (e.g. L"prop_equipment_flashlight_C") via
// getData() -> AddEquipment(). Returns AddEquipment's bool result; false on any reflection/call
// failure (logged). Game thread (ProcessEvent dispatch + actor spawn).
bool GiveFromClass(const std::wstring& className);

// Give the local player a record that already exists, through AddEquipment(record, return): no actor is spawned. A
// record with carried contents has them placed as it is written (save_record::WriteSaveRecord). False when the call
// could not run; `added` is AddEquipment's own answer, false with its hint on the screen. Game thread.
bool GiveRecord(const save_record::SaveRecord& r, bool& added);

// Take off what stands in equipment slot `slot` by the game's RemoveEquipment(slot, drop): an actor is spawned at the
// camera and loads the slot's record. With `drop` false it goes into the inventory, or stays in the world when it does
// not fit; with `drop` true it is left in the world. The slot is blanked either way. False when the call could not run;
// `removed` is the verb's answer. Game thread.
bool TakeOff(int32_t slot, bool drop, bool& removed);

}  // namespace ue_wrap::begin_equipment
