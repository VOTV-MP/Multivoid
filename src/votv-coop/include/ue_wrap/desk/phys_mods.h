// ue_wrap/desk/phys_mods.h -- engine access for the PHYSICAL MODULES of the desk and of its radar panel. Principle-7
// engine-wrapper layer: no network logic; coop::physmods_sync drives the mirror through here.
//
// physMods is a TArray<TEnumAsByte<enum_physicalModules>> on AanalogDScreenTest_C, fixed at 12 slots
// with 0 meaning empty. It is not a set: plugInModule refuses a type off its isModuleAllowed list and an
// occupied slot, never a type the desk already holds, so two modules of one type can sit on it. Three
// writers -- plugInModule (write into an empty slot, then K2_DestroyActor on the module prop), the unplug
// in actionOptionIndex, the E press (the module is reborn INTO THE HAND through lib.physModToActor and the
// slot goes to 0), and setData on save load, which calls updPhysMods. gatherData only READS it,
// marshalling the array into the save. updPhysMods() is the parameterless consumer re-runner and measures
// as a PURE function of the array -- per-slot socket visuals plus Contains-gated speed, lamp and shield
// effects, with no player references, spawns or audio -- so a mirror may call it.

#pragma once

#include <cstdint>
#include <string>

namespace ue_wrap::phys_mods {

// The radar panel (panel_radar_C, the desk's `radar`) holds four module slots of its own, `upgrades`, with the same enum and the
// same shape: setUpgSlot plugs, its actionOptionIndex unplugs, the desk's setData writes it on a save load, and updModules is the
// consumer (the slot meshes, the radar's colours, alarm, drawing, radius and sweep). Both are one array here: the desk's twelve
// slots, then the radar's four. A desk with no radar panel reads empty there.
inline constexpr int kDeskSlots = 12;
inline constexpr int kRadarSlots = 4;
inline constexpr int kSlots = kDeskSlots + kRadarSlots;

// enum_physicalModules' Auto Processing, the module the refiner's cap needs: without it the cap button reads
// "Upgrade Auto Processing to use" and the lights stay dark (the desk's updMaxLevelLights and cap press test it).
inline constexpr uint8_t kAutoProcessing = 3;

// Whether `arr` (kSlots bytes) holds the Auto Processing module in any slot of the desk.
inline bool HasAutoProcessing(const uint8_t arr[kSlots]) {
    for (int i = 0; i < kDeskSlots; ++i)
        if (arr[i] == kAutoProcessing) return true;
    return false;
}

// Resolve the physMods offset + updPhysMods on the desk class, the module
// base class (Aprop_physModule_C) and lib.physModToActor. Piggybacks
// console_desk::EnsureResolved for the desk class/instance. Ready through class_ready once the three classes
// are loaded, and again when any is listed anew; game thread.
bool EnsureResolved();

// Read both live arrays into out[kSlots] (a missing tail is zero-filled). False when unresolved / no desk.
bool ReadArray(uint8_t out[kSlots]);

// Wholesale write of all kSlots elements into the EXISTING engine allocations (fixed-size CDO arrays; never realloc). False when
// the desk's is too short; a radar that cannot take its four is said and left as it was.
bool WriteArray(const uint8_t in[kSlots]);

// Reflected desk updPhysMods() and radar updModules() -- re-run every consumer from the arrays.
// The caller holds the coop-side wire-apply guard.
bool CallUpdPhysMods();

// Is `cls` Aprop_physModule_C or a descendant (the per-byte module classes)?
bool IsModuleClass(void* cls);

// The actor `slot` is on: `desk`, or its radar panel (null when it has none). Game thread.
void* PanelOf(void* desk, int slot);

// The slot component for array index `slot` (the desk's physModSlots and the radar's moduleMeshes hold the
// slots' primitive components in array order), or null. Game thread.
void* SlotComponent(void* desk, int slot);

// The desk's plugInModule(holdActor = module, slot = SlotComponent(slot), player), or the radar's setUpgSlot: what a
// module carried onto the slot runs. True when the call dispatched; the array says whether the desk took
// it. Game thread.
bool CallPlugInModule(void* desk, void* module, int slot, void* player);

// A player's E on slot `slot`, as the game runs it: the desk's lookAt with a hit on the slot, which
// leaves no panel for the press to go to, then actionOptionIndex with the same hit. On a filled slot
// that is the unplug: the module goes to `player`'s hand and the slot to 0. True when both
// dispatched. The radar's press is asked for its options first, as the game asks: that names the slot. Game thread.
bool CallPressSlot(void* desk, void* player, int slot);

// lib.physModToActor(byte) -> the module class for `byte` (null on fail /
// unresolved / byte unmapped). Reflected static-library call on the lib CDO.
// It maps more than the desk takes (ATV upgrades, radar modules): IsModuleAllowed
// is the desk's own answer.
void* ClassForByte(uint8_t byte);

// Does the panel `slot` is on take a module of `byte`? The desk's own isModuleAllowed or the radar's allowedModules
// (fixed lists of types), asked once per byte and kept; a call that fails is asked
// again next time. False while unresolved. Game thread.
bool IsModuleAllowed(int slot, uint8_t byte);

// The byte a module CLASS encodes: reads the class's default object's module
// byte... NOT AVAILABLE statically-cheap; instead the reverse map is built by
// probing ClassForByte over the enum range once (cached). 0 = unknown.
uint8_t ByteForClass(void* cls);

}  // namespace ue_wrap::phys_mods
