// coop/dev/drill_wearables.h -- [dev] wearables that fill a player's equipment slots through the game's own AddEquipment,
// and a watch on the one hint the game says when it finds no free slot (coop/dev/equip_drill, pack_drill). Game thread.

#pragma once

namespace coop::dev::drill_wearables {

// More wearables than a player has slots, so every free slot is offered one. The second fanny pack fits beside the first;
// a second flashlight of another kind is the game's "type already equipped".
inline constexpr const wchar_t* kWearables[] = {
    L"prop_equipment_watches_C",     L"prop_equipment_fannypack_C",    L"prop_equipment_fannypack_C",
    L"prop_equipment_flashlight_b_C", L"prop_equipment_headphones_C",  L"prop_equipment_emf_C",
    L"prop_equipment_geiger_C",      L"prop_equipment_goldMedallion_C", L"prop_equipment_pearlBracelet_C",
    L"prop_equipment_mittens_C",     L"prop_equipment_woolboots_C",    L"prop_equipment_bunnyears_C",
};

// Watches every Blueprint addHint. True once the watch is live.
bool WatchNoSpace();
void UnwatchNoSpace();

// Whether "Not enough space" has been hinted since the last clear.
void ClearNoSpace();
bool SawNoSpace();

}  // namespace coop::dev::drill_wearables
