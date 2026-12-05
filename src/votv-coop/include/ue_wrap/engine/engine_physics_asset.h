// ue_wrap/engine/engine_physics_asset.h -- a UPhysicsAsset's constraint templates, read and written through
// reflection: ConstraintSetup (TArray<UPhysicsConstraintTemplate*>), each one's DefaultInstance
// (FConstraintInstance: the two bones, the two frames) and its ProfileInstance (FConstraintProfileProperties:
// bDisableCollision, ConeLimit, TwistLimit, LinearLimit, the projection members), and the bodies' solver iteration
// counts (SkeletalBodySetups). Every offset and size is read from the live FProperty chain
// the first time any call here runs and kept; a member that does not resolve, or whose size is not the one
// the access assumes, makes every call return false and change nothing, with the first miss logged once.
// Engine-wrapper layer (principle 7): no gameplay, network or coop state. The write calls change the
// asset object in memory, which the next SetPhysicsAsset (or any instantiation) of a component reads;
// they never touch a file. Game thread only.
// Implementation: src/ue_wrap/engine/engine_physics_asset.cpp.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>

namespace ue_wrap::engine::physics_asset {

// One constraint template's DefaultInstance, as it sits in memory now.
struct ConstraintInfo {
    std::wstring child;    // ConstraintBone1: the bone of frame 1
    std::wstring parent;   // ConstraintBone2: the bone of frame 2
    FVector pos1, pri1, sec1, pos2, pri2, sec2;
    bool disableCollision = false;  // ProfileInstance.bDisableCollision
};

// One constraint's angular limits, as the profile's ConeLimit and TwistLimit hold them. The degrees are
// required; every other member is -1 when the loaded struct does not reflect it. The motions are
// EAngularConstraintMotion (0 free, 1 limited, 2 locked); a soft flag is 0 or 1.
struct AngularLimits {
    float swing1 = 0.f, swing2 = 0.f, twist = 0.f;  // Swing1LimitDegrees, Swing2LimitDegrees, TwistLimitDegrees
    int swing1Motion = -1, swing2Motion = -1, twistMotion = -1;
    float coneStiffness = -1.f, coneDamping = -1.f, twistStiffness = -1.f, twistDamping = -1.f;
    int coneSoft = -1, twistSoft = -1;  // bSoftConstraint of the cone and of the twist
};

// One constraint's linear limit (the profile's LinearLimit). The motions are ELinearConstraintMotion (0 free, 1 limited,
// 2 locked); every member is -1 when the loaded struct does not reflect it.
struct LinearLimits {
    int xMotion = -1, yMotion = -1, zMotion = -1;
    float limit = -1.f;  // the distance of the limited motion, in cm
    float stiffness = -1.f, damping = -1.f;
    int soft = -1;  // bSoftConstraint
};

// One constraint's projection settings (the profile's ConstraintProfileProperties: bEnableProjection, bEnableSoftProjection and the
// four ProjectionLinear/AngularTolerance/Alpha floats, each offset read from the live property chain). A member the loaded
// struct does not reflect is -1.
struct ProjectionSettings {
    int enabled = -1, softEnabled = -1;  // 0 or 1
    float linearTolerance = -1.f, angularTolerance = -1.f, linearAlpha = -1.f, angularAlpha = -1.f;
};

// The physics bodies' own solver iteration counts (each USkeletalBodySetup's DefaultInstance: PositionSolverIterationCount and
// VelocitySolverIterationCount, one byte each), as the least and the greatest over the asset's bodies; -1 when unread.
struct BodySolverIterations {
    int bodies = 0;
    int positionMin = -1, positionMax = -1, velocityMin = -1, velocityMax = -1;
};

// The number of constraint templates in the asset's ConstraintSetup; -1 when the asset is dead or the
// layout did not resolve.
int ConstraintCount(void* physicsAsset);

// Read constraint `index`. False (`out` untouched) when the index, the asset or the layout is bad.
bool ReadConstraint(void* physicsAsset, int index, ConstraintInfo& out);

// DefaultInstance.Pos1 of constraint `index`.
bool WritePos1(void* physicsAsset, int index, const FVector& pos1);

// DefaultInstance.ProfileInstance.bDisableCollision of constraint `index`.
bool WriteDisableCollision(void* physicsAsset, int index, bool disable);

// Read constraint `index`'s angular limits. False (`out` untouched) when the index, the asset or the layout is bad, or
// the three degree members did not resolve.
bool ReadAngularLimits(void* physicsAsset, int index, AngularLimits& out);

// Write the three limit angles (degrees) of constraint `index`, and nothing else of its limits.
bool WriteSwingTwistDegrees(void* physicsAsset, int index, float swing1, float swing2, float twist);

// Write the three angular motions (0 free, 1 limited, 2 locked) of constraint `index`; false when a motion member is not
// reflected.
bool WriteAngularMotions(void* physicsAsset, int index, int swing1Motion, int swing2Motion, int twistMotion);

// Write bSoftConstraint of the cone and of the twist of constraint `index`; false when a flag is not reflected.
bool WriteSoftFlags(void* physicsAsset, int index, bool soft);

// Read constraint `index`'s linear limit. False (`out` untouched) when the index, the asset or the layout is bad, or
// the three motion members did not resolve.
bool ReadLinearLimits(void* physicsAsset, int index, LinearLimits& out);

// Write the three linear motions (0 free, 1 limited, 2 locked) of constraint `index`, and nothing else of its limit.
bool WriteLinearMotions(void* physicsAsset, int index, int xMotion, int yMotion, int zMotion);

// Read constraint `index`'s projection settings. False (`out` untouched) when the index, the asset or the layout is bad, or no
// projection member resolved.
bool ReadProjection(void* physicsAsset, int index, ProjectionSettings& out);

// Read the solver iteration counts of the asset's bodies (its SkeletalBodySetups array). False (`out` untouched) when the asset is
// dead, the array is empty or the members did not resolve.
bool ReadBodySolverIterations(void* physicsAsset, BodySolverIterations& out);

}  // namespace ue_wrap::engine::physics_asset
