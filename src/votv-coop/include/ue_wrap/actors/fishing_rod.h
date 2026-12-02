// ue_wrap/actors/fishing_rod.h -- engine access for the fishing rod and its line actor.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace ue_wrap::fishing_rod {

bool EnsureResolved();
bool IsFishingRod(void* actor);
bool IsFishingString(void* actor);

struct RodState {
    void* stringActor = nullptr;
    float length = 0.f;
    std::wstring bait;
};

struct StringState {
    FVector buoyLoc{};
    FRotator buoyRot{};
    FVector hookLoc{};
    FRotator hookRot{};
    void* catchedActor = nullptr;
    std::wstring bait;
    bool hasBuoy = false;
    bool hasHook = false;
};

bool ReadRodState(void* rodActor, RodState& out);
void* ReadRodHolder(void* rodActor);
bool WriteRodHolder(void* rodActor, void* playerActor);
bool CallHandUseLmb(void* rodActor, void* playerActor);
bool CallHandUseRmb(void* rodActor, void* playerActor);
bool CallScrollUp(void* rodActor);
bool CallScrollDown(void* rodActor);
bool ReadStringState(void* stringActor, StringState& out);
bool ReadWheelDelta(void* function, const uint8_t* locals, float& out);
int32_t GetMainPlayerOutParamOffset(void* function);
void* SpawnStringMirror(void* rodActor, const std::wstring& bait,
                        const FVector& location, const FRotator& rotation);
bool DriveStringMirror(void* mirror, void* rodActor, float length,
                       const FVector& buoyLoc, const FRotator& buoyRot,
                       const FVector& hookLoc, const FRotator& hookRot,
                       const std::wstring& bait, bool hasBait, bool attachCable);
void ResetCache();

}  // namespace ue_wrap::fishing_rod
