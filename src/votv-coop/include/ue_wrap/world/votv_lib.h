// ue_wrap/world/votv_lib.h -- thunks into VOTV's shared BP function library (lib_C).
//
// Engine-wrapper layer (principle 7): resolves the lib_C CDO + UFunctions once
// and exposes typed calls. No coop/network state.

#pragma once

#include "ue_wrap/core/reflection.h"   // FName

#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::votv_lib {

// Dispatch lib_C::step(Character, ...) -- THE shared footstep verb every VOTV
// walker funnels into (the local player's tick accumulator at mainPlayer uber
// @70973 and kerfurOmega.step both call it). It sphere-traces to the ground,
// picks the surface-material step cue (foot_def/grass/metal/snow/water/...),
// SpawnSoundAttached's it with att_default + conc_footsteps, and fires the
// steppedOn world reactions -- fully spatialized, possession-agnostic, nothing
// for us to re-implement. Silent on its own when airborne (no ground hit).
// Args mirror the local player's call (Z_offset=0, pitch 1.0, speedVolume=400)
// but for two. `volume` is the caller's: the BP multiplies it onto its internal
// clamp(MaxWalkSpeed/speedVolume, 0.5, 2.0) loudness, and the puppet stride
// emitter passes its own tuning. `callActor` is the character, where the local
// player's call passes null; lib_C tests it for int_objects and calls its
// `stepped`, which mainPlayer_C implements as an empty event. Returns false
// until lib_C resolves. Game thread (ProcessEvent).
bool CharacterStep(void* character, float volume, bool* groundHit = nullptr);

// Whether the machine's Custom Content rule is on, by lib_C's own test: `isCustom`, or with `sayWhenOff` `isCustom_func`,
// which also shows the game's line when it is off. False when the rule is off and when lib_C does not resolve. Game thread.
bool CustomContent(void* worldContext, bool sayWhenOff);

// Dispatch lib_C::addGloss(name, level, worldContext): the signal glossary of the machine's own profile gains
// `name` at `level`, or raises it (lib.cpp:4143-4175, its save_main through getMainSave). False until lib_C
// resolves, or when the name does not convert. Game thread (ProcessEvent).
bool AddGloss(const std::wstring& name, int32_t level, void* worldContext);

// Dispatch lib_C::setEvent(isEventActive, deactivateAmbientTrack, sender): the gamemode's running-event count and its
// senders list (ue_wrap/world/active_events.h) gain or give back `sender`. A false call takes one from the count
// whoever makes it, so only a listed sender makes it. False until lib_C resolves, or when the call fails. Game thread.
bool SetEvent(bool isEventActive, bool deactivateAmbientTrack, void* sender);

// Dispatch lib_C::addHint(text, type, false, worldContext): the hint widget on the machine's own HUD, its sound and
// icon picked by `type` (enum_notifyType) in ui_hint's begin; the machine's own enablePopups setting decides whether
// it shows (lib.cpp:1616). The new row is laid out before the game reads its width (ue_wrap/world/hint_rows.h). False
// until lib_C resolves, or when the text cannot be minted. Game thread.
bool AddHint(const std::wstring& text, uint8_t type, void* worldContext);

// Dispatch lib_C::setSettings(worldContext), the game's own settings apply: it runs the console commands and calls
// intComs_settingsApplied on every actor with the int_coms interface, mainPlayers among them (lib.cpp:659-711). False
// until lib_C resolves. Game thread.
bool SetSettings(void* worldContext);

// Dispatch lib_C::progressAdvancement(advancement, disablePopup, worldContext): the machine's own save gains one step
// of `advancement` (saveSlot.prAdvanc, its row added the first time), with the popup unless disabled. `finished` and
// `name` are the call's own out values, as a Blueprint caller reads them; outside the story mode the body does nothing
// and leaves them false and None. False until lib_C resolves, or when the call fails. Game thread (ProcessEvent).
bool ProgressAdvancement(ue_wrap::reflection::FName advancement, bool disablePopup, void* worldContext, bool& finished,
                         ue_wrap::reflection::FName& name);

// What lib_C::Prop To Object(name) answers: the class a prop name spawns as (null for a plain prop), whether it is a
// food, the row's `parseNameToObject` (the spawned actor's name is then stamped and its init() run, as the snack's
// script does) and the food row's bytes (a Fstruct_food, written to a spawned food's `foodData`). The lookup in
// list_props and list_food is the game's own, so what a snack's last use spawns is read from it.
struct PropObject {
    void* objectClass = nullptr;
    bool isFood = false;
    bool parseNameToObject = false;
    std::vector<uint8_t> foodData;
};

// Dispatch lib_C::Prop To Object(prop, worldContext). False until lib_C resolves, or when the call fails. A name the
// game does not know is answered by the game as a food with default data and no class. Game thread (ProcessEvent).
bool PropToObject(ue_wrap::reflection::FName prop, void* worldContext, PropObject& out);

}  // namespace ue_wrap::votv_lib
