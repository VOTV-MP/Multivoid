// coop/dev/flashlight_setup.h -- the dev flashlight setup: the autotests' helpers, and the rig's light held on.
//
// The autotest needs to give the player a flashlight and a charged battery, so that the light
// toggles. The shipping coop sync does NOT call them -- a save from normal play already has the
// flashlight equipped.
//
// [dev] rig_flashlight=on (the rig's launcher sets it for every run but the hands-on session, and
// for a run that tests the flashlight it stays off): at each milestone that follows a world coming
// up, the local player is made to hold a charged flashlight and the light is switched on through the
// game's own `flashlight` + `Flashlight Update`, so the peers' views show what they walk through.

#pragma once

namespace coop::dev::flashlight_setup {

// Give the local player a flashlight through the game's own equip path (ue_wrap/actors/
// begin_equipment: getData -> AddEquipment). Returns true if the game took it. Game thread only.
bool GiveFlashlight(void* mainPlayer);

// Write a full charge into the live saveSlot: battery = 100 (the scale is 0-100), and
// flashlightBattery = the prop_batts_C UClass. Both fields are found by name through
// FindPropertyOffset on saveSlot_C, so a recook that shifts BP offsets still works. Returns true on
// success. Game thread only.
bool SetBatteryFull(void* mainPlayer);

// High-level: ensure flashlight is equipped + battery is full. Reads
// mainPlayer.hasFlashlight to decide whether GiveFlashlight is needed.
// Logs the verified state. Game thread only.
bool EnsureFlashlightReady(void* mainPlayer);

// Called with every milestone the rig is told (coop/session/rig_ready.h): on hosting, world-ready,
// joined and solo-world, with rig_flashlight=on, posts the light-on apply to the game thread. Any
// thread; a no-op when the row is off.
void OnMilestone(const char* milestone);

// The slow charge top-up while the rig's light is on (the game drains the charge natively and an
// empty charge puts the light out). A latched read when the row is off. Game thread.
void Tick();

}  // namespace coop::dev::flashlight_setup
