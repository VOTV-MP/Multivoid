// ue_wrap/actors/wisp.cpp -- see ue_wrap/actors/wisp.h. Engine access for the VOTV Killer Wisp
// (Akillerwisp_C / FName "killerwisp_C").
//
// All field offsets are resolved from the live class via reflection (FindPropertyOffset)
// rather than hardcoded, so they stay correct across game builds (version-tagging rule).
// The known Alpha 0.9.0-n offsets (CXXHeaderDump/killerwisp.hpp) are kept only as a logged
// fallback if the reflected walk ever fails to find the property.

#include "ue_wrap/actors/wisp.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"  // SetFloatParameter (the particle's opacity)
#include "ue_wrap/engine/engine.h"       // SetAnimTickAlways (force-mesh-tick)
#include "ue_wrap/engine/engine_mainplayer.h"  // SetLightIntensity
#include "ue_wrap/core/fname_utils.h"  // StringToFName (the montage section, the wisp classes)
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"  // InstanceOffset, BoolOffset
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/trace.h"       // LineBlockedStatDyn (the canReach parity trace)
#include "ue_wrap/core/types.h"       // FVector (InGrabRange distance)

#include <atomic>
#include <cmath>
#include <cstdint>

namespace ue_wrap::wisp {
namespace {

namespace R = reflection;
namespace P = profile;

// Resolved once at EnsureResolved, then read-only (g_resolved release/acquire).
std::atomic<bool> g_resolved{false};

void*   g_wispCls       = nullptr;  // killerwisp_C UClass
int32_t g_tryGrabOff    = -1;       // tryGrab       (0x05D8, bool)
int32_t g_grabOff       = -1;       // grab          (0x0600, bool)
int32_t g_killedOff     = -1;       // killed        (0x0618, bool)
int32_t g_playerDmgOff  = -1;       // playerDamaged (0x0635, bool)
int32_t g_harmlessOff   = -1;       // harmless      (0x0658, bool)
int32_t g_targetOff     = -1;       // Target        (0x0610, APawn*)
void*   g_moveFn        = nullptr;  // moveToTarg() -- the walk to Target
void*   g_beamsFn       = nullptr;  // beamsEnds()
void*   g_walkFn        = nullptr;  // Walk() -- to Target, or to a random point with none

// Documented Alpha 0.9.0-n fallbacks (CXXHeaderDump/killerwisp.hpp).
constexpr int32_t kTryGrabFallback   = 0x05D8;
constexpr int32_t kGrabFallback      = 0x0600;
constexpr int32_t kKilledFallback    = 0x0618;
constexpr int32_t kPlayerDmgFallback = 0x0635;
constexpr int32_t kHarmlessFallback  = 0x0658;
constexpr int32_t kTargetFallback    = 0x0610;

int32_t ResolveOff(void* cls, const wchar_t* name, int32_t fallback) {
    int32_t off = R::FindPropertyOffset(cls, name);
    if (off < 0) {
        UE_LOGW("wisp: reflected %ls offset not found -- using fallback 0x%04X", name, fallback);
        off = fallback;
    }
    return off;
}

template <typename T>
T ReadAt(void* obj, int32_t off) {
    return *reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
}

}  // namespace

namespace {
// Resolve every killerwisp member from a KNOWN killerwisp_C UClass -- shared by
// EnsureResolved (FindClass path, probe/dev callers) and IsKillerWisp's candidate-class
// self-resolve (no GUObjectArray walk). Returns true once published.
bool ResolveFromClass(void* cls);
}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;

    void* cls = R::FindClass(P::name::NpcClass_KillerWisp);  // L"killerwisp_C"
    if (!cls) return false;  // BP class not loaded yet -- caller retries on a later tick
    return ResolveFromClass(cls);
}

namespace {
bool ResolveFromClass(void* cls) {
    if (g_resolved.load(std::memory_order_acquire)) return true;

    // The names below match the live CXXHeaderDump member spellings (note Target is upper-case);
    // the property lookup compares insensitively (reflection_props.cpp), so the casing is
    // documentation rather than a match condition.
    const int32_t tryGrabOff   = ResolveOff(cls, L"tryGrab",       kTryGrabFallback);
    const int32_t grabOff      = ResolveOff(cls, L"grab",          kGrabFallback);
    const int32_t killedOff    = ResolveOff(cls, L"killed",        kKilledFallback);
    const int32_t playerDmgOff = ResolveOff(cls, L"playerDamaged", kPlayerDmgFallback);
    const int32_t harmlessOff  = ResolveOff(cls, L"harmless",      kHarmlessFallback);
    const int32_t targetOff    = ResolveOff(cls, L"Target",        kTargetFallback);

    void* moveFn = R::FindFunction(cls, L"moveToTarg");
    void* walkFn = R::FindFunction(cls, L"Walk");
    if (!moveFn || !walkFn)
        UE_LOGW("wisp: moveToTarg=%p or Walk=%p not found -- a picked target is not walked to", moveFn, walkFn);

    g_wispCls      = cls;
    g_tryGrabOff   = tryGrabOff;
    g_grabOff      = grabOff;
    g_killedOff    = killedOff;
    g_playerDmgOff = playerDmgOff;
    g_harmlessOff  = harmlessOff;
    g_targetOff    = targetOff;
    g_moveFn       = moveFn;
    g_walkFn       = walkFn;
    g_beamsFn      = R::FindFunction(cls, L"beamsEnds");
    if (!g_beamsFn) UE_LOGW("wisp: beamsEnds not found -- a guest's copy draws its beams as straight lines");
    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("wisp: resolved killerwisp_C (grab@0x%X killed@0x%X playerDamaged@0x%X Target@0x%X "
            "moveToTarg=%p)", static_cast<unsigned>(grabOff), static_cast<unsigned>(killedOff),
            static_cast<unsigned>(playerDmgOff), static_cast<unsigned>(targetOff), moveFn);
    return true;
}
}  // namespace

bool IsKillerWisp(void* obj) {
    if (!obj) return false;
    if (!g_resolved.load(std::memory_order_acquire)) {
        // Self-resolve from the CANDIDATE's own class -- O(1), NO GUObjectArray walk (the
        // EnsurePlainWispResolved shape). This is load-bearing, not an optimisation: every
        // production caller (host attack Tick, client tear mirror, grab hold) gates on IsKillerWisp
        // BEFORE any member accessor that runs EnsureResolved, so without a self-resolve the
        // wrapper only ever resolved when the dev probe's unguarded ReadState ran, leaving the
        // whole killerwisp lane probe-armed-only. While unresolved this walks the candidate's parent
        // chain to killerwisp_C, one NameEquals per hop and at most 16 hops (as IsParkedClass bounds its
        // walk); a session that never spawns a killerwisp keeps paying that per tracked NPC per tick,
        // everyone else latches on the first real killerwisp. killerlamb_C is a subclass, and a lamb met
        // before any wisp resolves the lane from its parent.
        void* wispCls = nullptr;
        int   hops = 0;
        for (void* c = R::ClassOf(obj); c && !wispCls && hops < 16; c = R::SuperStructOf(c), ++hops)
            if (R::NameEquals(R::NameOf(c), P::name::NpcClass_KillerWisp)) wispCls = c;
        if (!wispCls || !ResolveFromClass(wispCls)) return false;
    }
    if (!g_wispCls) return false;
    void* cls = R::ClassOf(obj);
    if (!cls) return false;
    void* bases[1] = { g_wispCls };
    return R::IsDescendantOfAny(cls, bases, 1);  // class-or-subclass (bounded super walk)
}

bool ReadState(void* wisp, State& out) {
    if (!wisp || !EnsureResolved() || !IsKillerWisp(wisp)) return false;
    out.tryGrab       = ReadAt<bool>(wisp, g_tryGrabOff);
    out.grab          = ReadAt<bool>(wisp, g_grabOff);
    out.killed        = ReadAt<bool>(wisp, g_killedOff);
    out.playerDamaged = ReadAt<bool>(wisp, g_playerDmgOff);
    out.harmless      = ReadAt<bool>(wisp, g_harmlessOff);
    out.target        = ReadAt<void*>(wisp, g_targetOff);
    return true;
}

bool InGrabRange(void* wisp, void* target) {
    if (!wisp || !target) return false;
    // The BP grab-arm overlap radius (killerwisp.json @5702: SphereOverlapActors radius 550).
    constexpr float kGrabRadius   = 550.0f;
    constexpr float kGrabRadiusSq = kGrabRadius * kGrabRadius;
    // Never in range on an unknown position: this gates the kill's grab.
    ue_wrap::FVector w{}, t{};
    if (!ue_wrap::engine::TryGetActorLocation(wisp, w) || !ue_wrap::engine::TryGetActorLocation(target, t))
        return false;
    const float dx = w.X - t.X, dy = w.Y - t.Y, dz = w.Z - t.Z;
    return (dx * dx + dy * dy + dz * dz) <= kGrabRadiusSq;
}

float DistanceTo(void* wisp, void* target) {
    if (!wisp || !target) return 3.4e38f;
    ue_wrap::FVector w{}, t{};   // unread: as far as no target
    if (!ue_wrap::engine::TryGetActorLocation(wisp, w) || !ue_wrap::engine::TryGetActorLocation(target, t))
        return 3.4e38f;
    const float dx = w.X - t.X, dy = w.Y - t.Y, dz = w.Z - t.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool WriteTarget(void* wisp, void* pawnOrNull) {
    if (!wisp || !EnsureResolved() || !IsKillerWisp(wisp)) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(wisp) + g_targetOff) = pawnOrNull;
    return true;
}

bool CanReach(void* wisp, void* target, ue_wrap::trace::Hit& hit) {
    hit = {};
    if (!wisp || !target) return false;
    // canReach parity: the native gate traces lib_obj.obj_statDyn = {WorldStatic, WorldDynamic} with the target
    // itself ignored. Unresolvable -> blocked, the native default.
    ue_wrap::FVector start{}, end{};   // unread: blocked, as unresolvable is
    if (!ue_wrap::engine::TryGetActorLocation(wisp, start) || !ue_wrap::engine::TryGetActorLocation(target, end))
        return false;
    const uint8_t types[2] = {0, 1};
    return ue_wrap::trace::LineHitForObjects(wisp, start, end, types, 2, &target, 1, &hit) && !hit.blocked;
}

bool GrabSocketWorldLocation(void* wisp, ue_wrap::FVector& out) {
    void* mesh = BodyMesh(wisp);
    if (!mesh) return false;
    return ue_wrap::engine::GetBoneWorldLocationByName(mesh, L"playerGrab", out);
}

// ---- victim-side grab choreography (the native Capture player template) ---------------

namespace {
// mainPlayer-side grab-state members (the Capture template targets). Resolved once from
// the live local player's own class chain (FindBoolProperty climbs SuperStruct, so the
// APawn / SpringArm bitfields resolve through mainPlayer_C). Tri-state latch like the
// plain-wisp block: 0 unresolved / 1 ok / -1 permanently dead (member name drift).
std::atomic<int> g_grabStateResolve{0};
int32_t g_heldByte = -1;        uint8_t g_heldMask = 0;         // AmainPlayer_C::held
int32_t g_ctrlYawByte = -1;     uint8_t g_ctrlYawMask = 0;      // APawn::bUseControllerRotationYaw
int32_t g_lagOff = -1;                                          // AmainPlayer_C::lag (spring arm)
int32_t g_pawnCtrlByte = -1;    uint8_t g_pawnCtrlMask = 0;     // lag's bUsePawnControlRotation
void*   g_setMoveModeFn = nullptr;                              // UCharacterMovementComponent::SetMovementMode

constexpr uint8_t kMOVE_None    = 0;
constexpr uint8_t kMOVE_Walking = 1;

bool EnsureGrabStateResolved(void* localPlayer) {
    const int st = g_grabStateResolve.load(std::memory_order_acquire);
    if (st == 1) return true;
    if (st == -1) return false;
    void* cls = R::ClassOf(localPlayer);
    if (!cls) return false;
    // TRANSIENT misses (a component instance not yet live) leave the state at 0 so a
    // later grab retries; only a NAME miss on a live chain latches -1 (name drift --
    // retrying cannot heal it).
    void* cmc = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(localPlayer) + P::off::ACharacter_CharacterMovement);
    if (!cmc || !R::IsLive(cmc)) return false;
    const int32_t lagOff = R::FindPropertyOffset(cls, L"lag");
    void* lagComp = (lagOff >= 0)
        ? *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(localPlayer) + lagOff)
        : nullptr;
    if (lagOff >= 0 && (!lagComp || !R::IsLive(lagComp))) return false;
    int32_t heldByte = -1, ctrlYawByte = -1, pawnCtrlByte = -1;
    uint8_t heldMask = 0, ctrlYawMask = 0, pawnCtrlMask = 0;
    void* setMoveMode = R::FindDispatchFunction(R::ClassOf(cmc), L"SetMovementMode", nullptr);
    if (lagOff < 0 ||
        !R::FindBoolProperty(cls, L"held", heldByte, heldMask) ||
        !R::FindBoolProperty(cls, L"bUseControllerRotationYaw", ctrlYawByte, ctrlYawMask) ||
        !R::FindBoolProperty(R::ClassOf(lagComp), L"bUsePawnControlRotation",
                             pawnCtrlByte, pawnCtrlMask) ||
        !setMoveMode) {
        g_grabStateResolve.store(-1, std::memory_order_release);
        UE_LOGW("wisp: grab-choreography members unresolved (held/ctrlYaw/lag/pawnCtrlRot/"
                "SetMovementMode) -- victim grab degrades to the flat v1 death");
        return false;
    }
    g_heldByte = heldByte;       g_heldMask = heldMask;
    g_ctrlYawByte = ctrlYawByte; g_ctrlYawMask = ctrlYawMask;
    g_lagOff = lagOff;
    g_pawnCtrlByte = pawnCtrlByte; g_pawnCtrlMask = pawnCtrlMask;
    g_setMoveModeFn = setMoveMode;
    g_grabStateResolve.store(1, std::memory_order_release);
    UE_LOGI("wisp: resolved grab-choreography members (held@0x%X lag@0x%X)",
            static_cast<unsigned>(heldByte), static_cast<unsigned>(lagOff));
    return true;
}

void WriteBit(void* obj, int32_t byteOff, uint8_t mask, bool value) {
    uint8_t* b = reinterpret_cast<uint8_t*>(obj) + byteOff;
    if (value) *b |= mask; else *b &= static_cast<uint8_t>(~mask);
}

bool CallSetMovementMode(void* localPlayer, uint8_t mode) {
    void* cmc = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(localPlayer) + P::off::ACharacter_CharacterMovement);
    if (!cmc || !R::IsLive(cmc) || !g_setMoveModeFn) return false;
    ParamFrame f(g_setMoveModeFn);
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"NewMovementMode", mode);
    f.Set<uint8_t>(L"NewCustomMode", uint8_t{0});
    return ue_wrap::Call(cmc, f);
}
}  // namespace

bool ApplyGrabToLocalPlayer(void* wispActor, void* localPlayer) {
    if (!wispActor || !localPlayer || !R::IsLive(wispActor) || !R::IsLive(localPlayer)) return false;
    void* wispMesh = BodyMesh(wispActor);
    if (!wispMesh) { UE_LOGW("wisp: ApplyGrab -- no live wisp body mesh"); return false; }
    if (!EnsureGrabStateResolved(localPlayer)) return false;
    // The Capture template, in the bytecode's own order.
    if (!CallSetMovementMode(localPlayer, kMOVE_None))
        UE_LOGW("wisp: ApplyGrab -- SetMovementMode(None) failed (continuing)");
    if (!ue_wrap::engine::AttachActorToComponentSocket(localPlayer, wispMesh, L"playerGrab")) {
        // Attach is the load-bearing step: without it there is no ride -- restore movement.
        CallSetMovementMode(localPlayer, kMOVE_Walking);
        UE_LOGW("wisp: ApplyGrab -- socket attach FAILED, movement restored (flat death remains)");
        return false;
    }
    void* playerMesh = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(localPlayer) + P::off::ACharacter_Mesh);
    if (playerMesh && R::IsLive(playerMesh))
        ue_wrap::engine::SetSceneComponentVisibility(playerMesh, true, false);
    WriteBit(localPlayer, g_heldByte, g_heldMask, true);
    WriteBit(localPlayer, g_ctrlYawByte, g_ctrlYawMask, false);
    void* lagComp = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(localPlayer) + g_lagOff);
    if (lagComp && R::IsLive(lagComp))
        WriteBit(lagComp, g_pawnCtrlByte, g_pawnCtrlMask, false);
    UE_LOGI("wisp: ApplyGrab -- local player attached to 'playerGrab' (MOVE_None, held=1, "
            "camera decoupled) -- the native Capture template");
    return true;
}

bool ReleaseGrabOnLocalPlayer(void* localPlayer) {
    if (!localPlayer || !R::IsLive(localPlayer)) return false;
    if (g_grabStateResolve.load(std::memory_order_acquire) != 1) return false;  // never grabbed
    ue_wrap::engine::DetachActorFromParent(localPlayer);
    CallSetMovementMode(localPlayer, kMOVE_Walking);
    WriteBit(localPlayer, g_heldByte, g_heldMask, false);
    WriteBit(localPlayer, g_ctrlYawByte, g_ctrlYawMask, true);
    void* lagComp = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(localPlayer) + g_lagOff);
    if (lagComp && R::IsLive(lagComp))
        WriteBit(lagComp, g_pawnCtrlByte, g_pawnCtrlMask, true);
    UE_LOGI("wisp: ReleaseGrab -- local player detached, movement + camera flags restored");
    return true;
}

namespace {
bool CallVerb(void* wisp, void* fn) {
    if (!wisp || !fn || !IsKillerWisp(wisp)) return false;
    ue_wrap::ParamFrame f(fn);  // zero-arg verbs
    return f.valid() && ue_wrap::Call(wisp, f);
}
}  // namespace

bool MoveToTarget(void* wisp) { return EnsureResolved() && CallVerb(wisp, g_moveFn); }
bool PlaceBeamEnds(void* wisp) { return EnsureResolved() && CallVerb(wisp, g_beamsFn); }
bool Walk(void* wisp) { return EnsureResolved() && CallVerb(wisp, g_walkFn); }

// ---- tear-mirror substrate -----------------------------------------------------------

namespace {
// The killerWispAnim1 montage asset (the `fatality` section lives in it): found by its
// leaf name at a use, held while it lives, found again after it is gone.
CachedObjRef g_fatalityMontage;
void* g_montagePlayFn   = nullptr;  // UAnimInstance::Montage_Play
void* g_montageJumpFn   = nullptr;  // UAnimInstance::Montage_JumpToSection

void* BodyAnimInstance(void* wisp) {
    void* mesh = BodyMesh(wisp);
    if (!mesh) return nullptr;
    void* anim = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(mesh) + P::off::USkeletalMesh_AnimScriptInstance);
    return (anim && R::IsLive(anim)) ? anim : nullptr;
}
}  // namespace

void* BodyMesh(void* wisp) {
    if (!wisp || !EnsureResolved() || !IsKillerWisp(wisp)) return nullptr;
    void* mesh = *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(wisp) + P::off::ACharacter_Mesh);
    return (mesh && R::IsLive(mesh)) ? mesh : nullptr;
}

bool ForceMeshTick(void* wisp) {
    void* mesh = BodyMesh(wisp);
    if (!mesh) return false;
    return ue_wrap::engine::SetAnimTickAlways(mesh);
}

// ---- the swarm wisps' landing drive ------------------------------------------------------

namespace {
// The swarm wisp and its eight coloured siblings are separate classes, none a subclass of another, so each
// resolves its own members, from the actor in hand (no GUObjectArray walk). The caller retries per frame, and
// a missing member stays a cheap miss for as long as its class lives.
struct Lander {
    const wchar_t* cls;
    bool           onLanded;  // the class's own OnLanded shows its mesh and starts its particle (wisp_b)
    R::FName       name{};    // minted on first use
    R::BoolOffset  landed{L"landed"};
    bool           missSaid = false;
};
Lander g_landers[] = {
    {P::name::NpcClass_Wisp, false},    {P::name::NpcClass_WispW, false},   {P::name::NpcClass_WispBl, false},
    {P::name::NpcClass_WispO, false},   {P::name::NpcClass_WispP, false},   {P::name::NpcClass_WispG, false},
    {P::name::NpcClass_WispBlu, false}, {P::name::NpcClass_WispRed, false}, {P::name::NpcClass_WispB, true},
};

// The row of exactly `cls`; null for any other class. Two FName integers per row, never a rendered name.
Lander* LanderOf(void* cls) {
    static bool sNamed = false;
    if (!sNamed) {
        sNamed = true;
        for (Lander& l : g_landers) l.name = fname_utils::StringToFName(l.cls);
    }
    const R::FName& name = R::NameOf(cls);
    for (Lander& l : g_landers)
        if (l.name.ComparisonIndex == name.ComparisonIndex && l.name.Number == name.Number) return &l;
    return nullptr;
}
}  // namespace

bool DriveWispLanding(void* wispActor) {
    if (!wispActor || !R::IsLive(wispActor)) return false;
    void* const cls = R::ClassOf(wispActor);
    Lander* const lander = cls ? LanderOf(cls) : nullptr;
    if (!lander) return false;
    int32_t landedByte = -1;
    uint8_t landedMask = 0;
    void* const dirFn = R::FindDispatchFunctionCached(cls, L"dir");
    void* const onLandedFn = lander->onLanded ? R::FindDispatchFunctionCached(cls, L"OnLanded") : nullptr;
    if (!lander->landed.Of(wispActor, landedByte, landedMask) || !dirFn || (lander->onLanded && !onLandedFn)) {
        if (!lander->missSaid) {
            lander->missSaid = true;
            UE_LOGW("wisp: %ls lacks a member of its landing (landed, dir or OnLanded) -- its mirrors never land",
                    lander->cls);
        }
        return false;
    }
    if (onLandedFn) {
        ue_wrap::ParamFrame shown(onLandedFn);  // the hit stays zeroed: the graph does not read it
        if (!shown.valid() || !ue_wrap::Call(wispActor, shown)) return false;
    }
    // Replay the native landing edge exactly as the class's own tick would: landed := true (a plain BP bool the
    // graph writes inline -- no setter exists, so the masked byte write is the game's own mechanism), then
    // dir(true) -> the fade timeline forward, dispatched through the normal UFunction path.
    *(reinterpret_cast<uint8_t*>(wispActor) + landedByte) |= landedMask;
    ue_wrap::ParamFrame f(dirFn);
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"Condition", 1);
    return ue_wrap::Call(wispActor, f);
}

bool DarkenUnlandedWisp(void* wispActor) {
    if (!wispActor || !R::IsLive(wispActor)) return false;
    static R::InstanceOffset sLight(L"PointLight");
    static R::InstanceOffset sEffect(L"eff_wisp");
    const int32_t lightOff = sLight.Of(wispActor);
    const int32_t effectOff = sEffect.Of(wispActor);
    if (lightOff < 0 || effectOff < 0) return false;
    auto* const base = static_cast<uint8_t*>(wispActor);
    void* const light = *reinterpret_cast<void**>(base + lightOff);
    void* const effect = *reinterpret_cast<void**>(base + effectOff);
    const bool dimmed = ue_wrap::engine::SetLightIntensity(light, 0.f);
    const bool clear = effect && R::IsLive(effect) && ue_wrap::component_calls::SetFloatParameter(effect, L"opac", 0.f);
    return dimmed && clear;
}

bool ReadConsume(void* wispActor, bool& consume) {
    if (!wispActor || !R::IsLive(wispActor)) return false;
    static R::BoolOffset sConsume{L"consume"};
    int32_t byte = -1;
    uint8_t mask = 0;
    if (!sConsume.Of(wispActor, byte, mask)) return false;
    consume = (*(reinterpret_cast<const uint8_t*>(wispActor) + byte) & mask) != 0;
    return true;
}

bool ReadGlow(void* wispActor, Glow& out) {
    if (!wispActor || !R::IsLive(wispActor)) return false;
    static R::BoolOffset sLanded{L"landed"};
    static R::InstanceOffset sEffect(L"eff_wisp");
    static R::InstanceOffset sLight(L"PointLight");  // the black wisp declares none
    static R::InstanceOffset sIntensity(L"Intensity");
    int32_t byte = -1;
    uint8_t mask = 0;
    const int32_t effectOff = sEffect.Of(wispActor);
    if (effectOff < 0 || !sLanded.Of(wispActor, byte, mask)) return false;
    auto* const base = static_cast<const uint8_t*>(wispActor);
    out = Glow{};
    out.landed = (base[byte] & mask) != 0;
    void* const effect = *reinterpret_cast<void* const*>(base + effectOff);
    float opacity = -1.f;
    if (ue_wrap::component_calls::ReadFloatParameter(effect, L"opac", opacity)) out.opacity = opacity;
    const int32_t lightOff = sLight.Of(wispActor);
    void* const light = lightOff >= 0 ? *reinterpret_cast<void* const*>(base + lightOff) : nullptr;
    if (light && R::IsLive(light)) {
        const int32_t at = sIntensity.Of(light);
        if (at >= 0) out.light = *reinterpret_cast<const float*>(static_cast<const uint8_t*>(light) + at);
    }
    return true;
}

bool PlayFatalityMontage(void* wisp) {
    void* anim = BodyAnimInstance(wisp);
    if (!anim) { UE_LOGW("wisp: PlayFatalityMontage -- no live body AnimInstance"); return false; }
    // The montage goes with the wisp's class, so it is held by slot; the two AnimInstance functions stay.
    if (!g_fatalityMontage.Alive())
        g_fatalityMontage.Set(R::FindObject(L"killerWispAnim1_Skeleton_Montage", L"AnimMontage"));
    void* const montage = g_fatalityMontage.Get();
    if (!g_montagePlayFn || !g_montageJumpFn) {
        if (void* aiCls = R::FindClass(L"AnimInstance")) {
            if (!g_montagePlayFn) g_montagePlayFn = R::FindFunction(aiCls, L"Montage_Play");
            if (!g_montageJumpFn) g_montageJumpFn = R::FindFunction(aiCls, L"Montage_JumpToSection");
        }
    }
    if (!montage || !g_montagePlayFn) {
        UE_LOGW("wisp: PlayFatalityMontage -- montage asset=%p or Montage_Play=%p unresolved "
                "(tear degrades to force-tick + gibs)", montage, g_montagePlayFn);
        return false;
    }
    // Montage_Play(MontageToPlay, InPlayRate=1.0, ...) -- the rest defaults (zero-init).
    {
        ue_wrap::ParamFrame f(g_montagePlayFn);
        if (!f.valid()) return false;
        f.Set<void*>(L"MontageToPlay", montage);
        f.Set<float>(L"InPlayRate", 1.0f);
        if (!ue_wrap::Call(anim, f)) { UE_LOGW("wisp: Montage_Play call failed"); return false; }
    }
    // Montage_JumpToSection('fatality', Montage). Skip-tolerant: if the jump fn is
    // missing the montage still plays from the start (which begins with grab/d1.. anyway).
    if (g_montageJumpFn) {
        R::FName section = ue_wrap::fname_utils::StringToFName(L"fatality");
        ue_wrap::ParamFrame f(g_montageJumpFn);
        if (f.valid()) {
            f.SetRaw(L"SectionName", &section, sizeof(section));
            f.Set<void*>(L"Montage", montage);
            ue_wrap::Call(anim, f);
        }
    }
    return true;
}

}  // namespace ue_wrap::wisp
