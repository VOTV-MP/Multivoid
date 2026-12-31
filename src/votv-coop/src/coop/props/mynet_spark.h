// src/coop/props/mynet_spark.h -- private to coop/props/prop_act_critter: a switched-off Mynet's hit, read, and its sparks, shown.

#pragma once

#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::mynet_spark {

// The hit a ComponentHit body was called with: whether it sparks, and the point struck.
bool HardHit(const ue_wrap::script_gate::Call& c, ue_wrap::FVector& at);

// Whether a point told by another machine lies on the prop, false for a NaN too.
bool Near(void* prop, const ue_wrap::FVector& at);

// The struck point from the prop's own place, whole centimetres in ten bits an axis; never negative.
int32_t Pack(void* prop, const ue_wrap::FVector& at);

// The burst and the bolt as its body gives them, with no bounce: the point's side of the prop stands in for the surface's normal.
void Show(void* prop, int32_t packed);

bool InMyHand(void* prop);   // this machine's own player carries it, by the physical grip or in the hand

}  // namespace coop::mynet_spark
