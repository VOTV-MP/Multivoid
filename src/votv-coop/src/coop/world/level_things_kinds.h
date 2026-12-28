// src/coop/world/level_things_kinds.h -- private to coop/world/level_things: each kind of level thing, its state read and written by
// its own bodies, and the two things of the level whose dice are not a state (the graffiti's place, a fence's tilt).

#pragma once

#include "coop/world/level_things.h"

#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>

namespace coop::level_things::kinds {

constexpr const wchar_t* kDish = L"dish_Child_C";
constexpr const wchar_t* kLamp = L"lampPost_C";
constexpr const wchar_t* kPrint = L"fprints_C";
constexpr const wchar_t* kFreezer = L"freezerAudioBox_C";
constexpr const wchar_t* kWalker = L"NewBlueprint16_C";
constexpr const wchar_t* kPicture = L"NewBlueprint41_C";
constexpr const wchar_t* kPlushSpawner = L"ABplushSpawner_C";
constexpr const wchar_t* kGraffiti = L"rorGraf_C";

// A kind that keeps a state: a number of 24 bits at most, which a cue's float holds whole.
struct StateRow {
    const wchar_t* cls;
    const char* what;
    bool (*read)(void* thing, uint32_t& on);
    bool (*put)(void* thing, uint32_t on);
};
constexpr size_t kKinds = static_cast<size_t>(Kind::Count);
extern const StateRow kStates[kKinds];

// A thing's name in the level, hashed: the same on every machine, whatever order the world made them in.
uint32_t IdOf(void* thing);

void* Ref(void* obj, const wchar_t* name);                                          // a live object it names, or null
bool Is(ue_wrap::reflection::BoolOffset& prop, void* thing);
void PutFlag(ue_wrap::reflection::BoolOffset& prop, void* thing, bool on);
extern ue_wrap::reflection::BoolOffset g_vis, g_isVis, g_seen;                      // the picture's

// The graffiti: false while it is not shown yet. Its pattern follows its place, so every machine draws one.
bool ReadGraffiti(void* graffiti, ue_wrap::FVector& at, ue_wrap::FRotator& turn);
void InkGraffiti(void* graffiti, const ue_wrap::FVector& at);
void PutGraffiti(void* graffiti, const ue_wrap::FVector& at, const ue_wrap::FRotator& turn);

// The bones' skeleton, which ends itself after a second.
bool RaiseBones(const ue_wrap::FVector& at);

// Every plank fence of the level built once more, each plank's tilt from the fence's name and the plank's number.
void SettleFences();

}  // namespace coop::level_things::kinds
