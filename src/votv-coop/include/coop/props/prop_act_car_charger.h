// coop/props/prop_act_car_charger.h -- the car battery charger's two clips, as a family of prop_act (coop/props/prop_act_families): the
// host's.
//
// The charger (prop_carBatteryCharger_C) charges an ATV's battery that lies beside it as a prop: a player drags its red and blue clips
// onto the battery's pins. The clips and the charge were each copy's own, so a battery charged for the player who clipped it and for no
// one else. A drag stays the player's own; a client's release is asked of the host, which puts the clip on its copy. Which battery and
// pin each clip is on, the full mark and the charge are the family's state: told at each clip and each percent, and in a joiner's
// snapshot. The host's tick alone charges, or blows up clips put on wrong. The mains cord is coop/interactables/cord_sync's. Game thread.
#pragma once

namespace coop::prop_act_car_charger {

inline constexpr int kClips = 2;   // 0 the red, 1 the blue

// The live battery a clip is on (null for none) and whether it is on the red pin. For the [dev] car charger drill.
void* ClipBattery(void* charger, int clip, bool& toRed);
// CLIENT: a prop's copy was bound to its element id (remote_prop::RegisterPropMirror). A battery's lets the chargers whose clips
// named it before it was here take their state again.
void OnBound(void* actor);
// The red of the drill (car_charger_gate_off): a client's clip and charge stay its own copy's, as they were before this family.
bool GateOff();

}  // namespace coop::prop_act_car_charger
