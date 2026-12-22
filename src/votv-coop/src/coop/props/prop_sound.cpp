// coop/props/prop_sound.cpp -- see coop/props/prop_sound.h.

#include "coop/props/prop_sound.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/world_identity.h"

#include <chrono>
#include <cstdint>

namespace coop::prop_sound {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;

// An asset the game's own Blueprints hold, found by its name at its first use in a world and held by slot and serial, so one the
// collector took reads as gone. The search is a walk of the object array, which a player feels: while the asset is not there a
// play asks again at most once in five seconds, and the first miss of a world is said.
struct NamedAsset {
    const wchar_t* name;
    const wchar_t* classes[2];   // asked in this order; the second may be null
    ue_wrap::CachedObjRef ref{};
    uint32_t world = 0;
    bool said = false;
    std::chrono::steady_clock::time_point nextAsk{};
};
constexpr const wchar_t* kCueClass = L"SoundCue";
constexpr const wchar_t* kWaveClass = P::name::SoundWaveClass;
constexpr const wchar_t* kAttenuationClass = L"SoundAttenuation";
NamedAsset sAttDefault{L"att_default", {kAttenuationClass, nullptr}};
NamedAsset sAttSmall{L"att_small", {kAttenuationClass, nullptr}};
NamedAsset sUse{L"use", {kWaveClass, kCueClass}};
NamedAsset sSwitchClick{L"lightswitch", {kWaveClass, kCueClass}};
NamedAsset sShutter{L"digcam", {kWaveClass, kCueClass}};
NamedAsset sFaucetClick{L"door0_open", {kWaveClass, nullptr}};
NamedAsset sSwing{L"swing", {kWaveClass, kCueClass}};
NamedAsset sDeny{L"button_keypad_deny", {kWaveClass, kCueClass}};
NamedAsset sSplash{L"water_splash_Cue", {kCueClass, nullptr}};
NamedAsset sMreOpen{L"mreOpen_Cue", {kCueClass, nullptr}};
NamedAsset sPour{L"fuel1", {kCueClass, kWaveClass}};
NamedAsset sInventoryBlip{L"inventory_Cue", {kCueClass, kWaveClass}};

void* Found(NamedAsset& a) {
    constexpr std::chrono::seconds kAskGap{5};
    const uint32_t world = ue_wrap::world_identity::Generation();
    if (world != a.world) {
        a.world = world;
        a.said = false;
        a.nextAsk = {};
    }
    if (void* const live = a.ref.Get()) return live;
    const auto now = std::chrono::steady_clock::now();
    if (now < a.nextAsk) return nullptr;
    a.nextAsk = now + kAskGap;
    void* found = nullptr;
    for (const wchar_t* cls : a.classes)
        if (!found && cls) found = R::FindObject(a.name, cls);
    a.ref.Set(found);
    if (!found && !a.said) {
        a.said = true;
        UE_LOGW("prop_sound: the asset '%ls' is not loaded in this world -- its sound is not played as the game's", a.name);
    }
    return found;
}

// The game's standard world-sound envelope -- the SAME asset the native
// pickup call passes (mainPlayer uber @100337 `obj<att_default>`), so using
// it IS native parity, not borrowing. Passing null would play the cue
// UNattenuated (audible map-wide).
// Fallback: a runtime-built default sphere (rooted by the wrapper) if the
// cooked asset is not found under this name.
void* ResolveAttenuation() {
    if (void* const cooked = Found(sAttDefault)) return cooked;
    static void* sAtt = nullptr;   // rooted by its builder, so it lives for the process
    if (!sAtt) {
        ue_wrap::engine::SoundAttenuationConfig cfg{};  // default sphere 20m/200m
        sAtt = ue_wrap::engine::SpawnSoundAttenuation(cfg);
        if (sAtt) UE_LOGW("prop_sound: cooked att_default not found -- using a runtime default-sphere attenuation");
    }
    return sAtt;
}

// Which row of the material's Fstruct_physSound to pull.
enum class PhysCue { kSoft, kImpact, kDamaged };

// The FRESH DataTable lookup the local grab itself does (mainPlayer uber
// @100003: lib_C::physSound(hit.PhysMat)). The lookup's `return` bool is the
// @100067 row-miss gate: false -> NO sound, same as the local grabber hears
// for unmapped materials. Null physmat / unresolved lib -> null. `which`
// selects the row: kSoft = the grab pickup cue; kImpact = the land/impact thud; kDamaged = the prop breaking.
void* CueFromPhysMat(void* physmat, void* worldCtx, PhysCue which) {
    if (!physmat || !R::IsLive(physmat)) return nullptr;
    static void* sLibCdo = nullptr;
    static void* sPhysSoundFn = nullptr;
    if (!sLibCdo || !sPhysSoundFn) {
        if (void* cls = R::FindClass(L"lib_C")) {
            sLibCdo = R::FindClassDefaultObject(L"lib_C");
            sPhysSoundFn = R::FindFunction(cls, L"physSound");
        }
    }
    if (!sLibCdo || !sPhysSoundFn) return nullptr;
    ue_wrap::ParamFrame f(sPhysSoundFn);
    f.Set<void*>(L"PhysMat", physmat);
    f.Set<void*>(L"__WorldContext", worldCtx);
    if (!ue_wrap::Call(sLibCdo, f) || !f.Get<bool>(L"return")) return nullptr;
    // The head of the Fstruct_physSound out-param, in field order: three cue rows,
    // of which we read the impact one and the soft one (soft_30).
    struct PhysSoundHead { void* step; void* impact; void* soft; void* damaged; };
    const PhysSoundHead head = f.Get<PhysSoundHead>(L"Data");
    void* cue = which == PhysCue::kImpact ? head.impact : which == PhysCue::kDamaged ? head.damaged : head.soft;
    return (cue && R::IsLive(cue)) ? cue : nullptr;
}

}  // namespace

void PlayGrabSound(void* propActor) {
    if (!propActor || !R::IsLive(propActor)) return;
    void* soft = nullptr;
    const char* path = nullptr;
    if (ue_wrap::prop::IsDescendantOfProp(propActor)) {
        // prop_C path: the physicsImpact component caches both the material row and the
        // PhysMat. Tier 1 (fast) reads the CACHED physSoundData.soft_30 -- but a
        // never-impacted prop's cache can be EMPTY, since it fills lazily, so a null
        // cache is NOT a row miss and tier 2 redoes the fresh lookup from the
        // component's own PhysMat.
        void* impactComp = *reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(propActor) + P::off::Aprop_physicsImpact);
        if (!impactComp || !R::IsLive(impactComp)) {
            UE_LOGI("prop_sound: grab cue SKIP -- physicsImpact null/dead (prop=%p)", propActor);
            return;
        }
        soft = *reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(impactComp) +
            P::off::CompPhysImpact_physSoundData + P::off::FstructPhysSound_soft);
        path = "cache";
        if (!soft || !R::IsLive(soft)) {
            path = "fresh";
            void* physmat = *reinterpret_cast<void**>(
                reinterpret_cast<uint8_t*>(impactComp) + P::off::CompPhysImpact_PhysMat);
            soft = CueFromPhysMat(physmat, propActor, PhysCue::kSoft);
        }
    } else {
        // Generic-actor path: the trash clump derives from plain Actor DESPITE the prop_
        // name, so pile and clump grabs were silent on peers while the grabber natively
        // heard the garbage soft cue. Resolve the physmat the way the grabber's trace
        // did -- root surface material -> physical material -- and feed the same
        // physSound lookup.
        path = "root-mat";
        soft = CueFromPhysMat(
            ue_wrap::engine::GetActorRootPhysicalMaterial(propActor), propActor, PhysCue::kSoft);
    }
    if (!soft || !R::IsLive(soft)) {
        UE_LOGI("prop_sound: grab cue SKIP -- no soft cue (%s miss; actor=%p)",
                path, propActor);
        return;
    }
    void* att = ResolveAttenuation();
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(propActor, loc)) return;   // no place to play it at
    // Native: vol 0.5 / pitch 1.0 at hit.Location + Normal*10; the prop's own
    // location is the faithful receiver-side stand-in for the grab point.
    ue_wrap::engine::PlaySoundAtLocation(propActor, soft, loc, att, 0.5f, 1.0f);
    UE_LOGI("prop_sound: grab cue (%s) at (%.0f, %.0f, %.0f)", path, loc.X, loc.Y, loc.Z);
}

void PlayUseClick(void* propActor) {
    if (!propActor || !R::IsLive(propActor)) return;
    // SoundWave /Game/audio/effects/use -- THE fixed E-action feedback. Native:
    // useAction plays PlaySound2D(use, 0.25, 1.0) on the GRABBER only, right after
    // pickupObject (useAction @2181/@305/@3156/@3337 -- every successful E branch
    // ends in it). It is the "always the same single sound" of a grab; 2D and
    // collector-only, so peers natively hear nothing -- this spatializes it at the
    // grabbed prop, the same synthesis the throw whoosh uses. Volume 0.5 not 0.25:
    // the native figure is in-ear 2D, and a world source rolls off through
    // att_default, so 0.5 lands a bystander at grab-watching range near the
    // grabber's perceived loudness.
    void* const use = Found(sUse);
    if (!use) return;
    void* att = ResolveAttenuation();
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(propActor, loc)) return;   // no place to play it at
    ue_wrap::engine::PlaySoundAtLocation(propActor, use, loc, att, 0.5f, 1.0f);
    UE_LOGI("prop_sound: use click at (%.0f, %.0f, %.0f)", loc.X, loc.Y, loc.Z);
}

bool PlaySwitchClick(void* prop) {
    if (!prop || !R::IsLive(prop)) return false;
    void* const sound = Found(sSwitchClick);
    ue_wrap::FVector loc{};
    if (!sound || !ue_wrap::engine::TryGetActorLocation(prop, loc)) return false;
    ue_wrap::engine::PlaySoundAtLocation(prop, sound, loc, ResolveAttenuation(), 0.25f, 1.0f);
    return true;
}

void* NearFieldAttenuation() {
    static void* sNear = nullptr;
    static bool sFailed = false;   // a failed build is said once and not retried
    if (!sNear && !sFailed) {
        ue_wrap::engine::SoundAttenuationConfig cfg{};   // sphere, as att_default is
        cfg.distanceAlgorithm = 0;                       // linear, as att_default is
        // Two chosen numbers, not measured ones. 3 m: a player standing at the device, arm's reach of a desk or a switch,
        // hears it as the presser does. 20 m: past the room the device stands in, so the same press is not heard across
        // the base. The game's own att_default is full within 5 m and audible to 155 m.
        cfg.extents[0] = kNearFullCm;                    // full volume within 3 m
        cfg.falloffDistance = kNearSilentCm - kNearFullCm;   // silent 17 m further out, 20 m from the source
        sNear = ue_wrap::engine::SpawnSoundAttenuation(cfg);
        if (sNear) UE_LOGI("prop_sound: near-field attenuation built (full within %.0f cm, silent past %.0f cm)",
                           cfg.extents[0], cfg.extents[0] + cfg.falloffDistance);
        else {
            sFailed = true;
            UE_LOGE("prop_sound: the near-field attenuation could not be built (SpawnSoundAttenuation returned null) -- "
                    "desk and device replays keep their own falloff and 2D sounds are not placed; said once, not retried");
        }
    }
    return sNear;
}

bool PlaySoundAtActor(void* actor, void* sound, float volume, float pitch) {
    if (!actor || !sound || !R::IsLive(actor)) return false;
    void* const nearFalloff = NearFieldAttenuation();
    if (!nearFalloff) return false;   // not built (said once there): no sound rather than one with no falloff
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(actor, loc)) return false;
    ue_wrap::engine::PlaySoundAtLocation(actor, sound, loc, nearFalloff, volume, pitch);
    return true;
}

bool PlayShutterAt(void* worldCtx, const ue_wrap::FVector& loc) {
    if (!worldCtx || !R::IsLive(worldCtx)) return false;
    void* const sound = Found(sShutter);
    if (!sound) return false;
    ue_wrap::engine::PlaySoundAtLocation(worldCtx, sound, loc, ResolveAttenuation(), 1.0f, 1.0f);
    return true;
}

bool PlayFaucetClick(void* faucet) {
    if (!faucet || !R::IsLive(faucet)) return false;
    void* const sound = Found(sFaucetClick);
    if (!sound) return false;
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(faucet, loc)) return false;
    // The native 0.25 is in-ear, as the use click's is.
    ue_wrap::engine::PlaySoundAtLocation(faucet, sound, loc, ResolveAttenuation(), 0.5f, 1.0f);
    return true;
}

void PlayThrowWhoosh(void* propActor) {
    if (!propActor || !R::IsLive(propActor)) return;
    // SoundWave /Game/audio/effects/swing -- THE native throw whoosh, played
    // by BOTH throw variants (@16057 / @16826).
    void* const swing = Found(sSwing);
    if (!swing) return;
    void* att = ResolveAttenuation();
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(propActor, loc)) return;   // no place to play it at
    // Native: PlaySound2D(swing, 0.8, 1.05) on the thrower only. Spatializing
    // at the released prop is the receiver-side synthesis (deliberate
    // improvement -- natively NOBODY else hears a throw).
    ue_wrap::engine::PlaySoundAtLocation(propActor, swing, loc, att, 0.8f, 1.05f);
    UE_LOGI("prop_sound: swing whoosh at (%.0f, %.0f, %.0f)", loc.X, loc.Y, loc.Z);
}

void PlayDamagedSound(void* propActor) {
    if (!propActor || !R::IsLive(propActor)) return;
    // prop_pryablePlank_C::crowbarOpen's last step: lib_C::physSound of the body's material, and when the row
    // exists its `damaged` cue at the body's bounds, vol 1.0 / pitch 1.0 / att_default.
    void* damaged = CueFromPhysMat(
        ue_wrap::engine::GetActorRootPhysicalMaterial(propActor), propActor, PhysCue::kDamaged);
    if (!damaged || !R::IsLive(damaged)) {
        UE_LOGI("prop_sound: damaged cue SKIP -- no damaged cue (root-mat miss; prop=%p)", propActor);
        return;
    }
    void* att = ResolveAttenuation();
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(propActor, loc)) return;
    ue_wrap::engine::PlaySoundAtLocation(propActor, damaged, loc, att, 1.0f, 1.0f);
}

void PlayLandSound(void* propActor) {
    if (!propActor || !R::IsLive(propActor)) return;
    // The pile's landed-material IMPACT cue (physSound.impact) -- the sibling of the
    // grab's soft cue. A pile is a plain actor (not Aprop_C), so resolve the physmat
    // the same way the generic-actor grab path does: root surface material ->
    // physical material -> the physSound row. Silent on a row miss (native parity,
    // the @100067 gate). Neither the clump-to-pile conversion nor the pile's
    // BeginPlay and init play an explicit sound; the native "thud" IS this material
    // impact.
    void* impact = CueFromPhysMat(
        ue_wrap::engine::GetActorRootPhysicalMaterial(propActor), propActor, PhysCue::kImpact);
    if (!impact || !R::IsLive(impact)) {
        UE_LOGI("prop_sound: land thud SKIP -- no impact cue (root-mat miss; pile=%p)", propActor);
        return;
    }
    void* att = ResolveAttenuation();
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(propActor, loc)) return;   // no place to play it at
    // Native flesh_impact PlaySoundAtLocation params: vol 1.0 / pitch 1.0 / att_default.
    ue_wrap::engine::PlaySoundAtLocation(propActor, impact, loc, att, 1.0f, 1.0f);
    UE_LOGI("prop_sound: pile land thud at (%.0f, %.0f, %.0f)", loc.X, loc.Y, loc.Z);
}

void PlayDenyClick(void* playerActor) {
    if (!playerActor || !R::IsLive(playerActor)) return;
    // SoundWave /Game/audio/effects/button_keypad_deny -- THE game's own
    // save-denied/failed click (analogDScreenTest uber @23927 plays it PlaySound2D
    // vol 0.5 / pitch 1.0 on the play-screen save deny; the keypad deny is the same
    // asset). Device occupancy plays it on the peer whose E-press hit a busy device.
    // Spatialized AT the denied player, so it is full volume in their own ears
    // (distance ~0), matching the native 2D loudness.
    void* const deny = Found(sDeny);
    if (!deny) return;
    void* att = ResolveAttenuation();
    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(playerActor, loc)) return;   // no place to play it at
    ue_wrap::engine::PlaySoundAtLocation(playerActor, deny, loc, att, 0.5f, 1.0f);
    UE_LOGI("prop_sound: deny click at (%.0f, %.0f, %.0f)", loc.X, loc.Y, loc.Z);
}

void PlaySpillSplashAt(void* worldCtx, const ue_wrap::FVector& loc) {
    if (!worldCtx || !R::IsLive(worldCtx)) return;
    // SoundCue water_splash_Cue and att_small: what grimeProjectile_C's tick plays where it lands.
    void* const cue = Found(sSplash);
    if (!cue) return;
    void* const att = Found(sAttSmall);
    ue_wrap::engine::PlaySoundAtLocation(worldCtx, cue, loc, att ? att : ResolveAttenuation(), 0.5f, 1.25f);
}

void PlayMreOpenAt(void* worldCtx, const ue_wrap::FVector& loc) {
    if (!worldCtx || !R::IsLive(worldCtx)) return;
    // mreOpen_Cue at att_small: what prop_food_mre_C's actionOptionIndex plays at its mesh.
    void* const cue = Found(sMreOpen);
    if (!cue) return;
    void* const att = Found(sAttSmall);
    ue_wrap::engine::PlaySoundAtLocation(worldCtx, cue, loc, att ? att : ResolveAttenuation(), 1.0f, 1.0f);
}

void PlayBottlePourAt(void* worldCtx, const ue_wrap::FVector& loc) {
    if (!worldCtx || !R::IsLive(worldCtx)) return;
    // fuel1 at att_default: what prop_snack_beer_C's tick plays beside each pour.
    void* const cue = Found(sPour);
    if (!cue) return;
    ue_wrap::engine::PlaySoundAtLocation(worldCtx, cue, loc, ResolveAttenuation(), 0.5f, 1.0f);
}

void PlayInventoryBlipAt(void* worldCtx, const ue_wrap::FVector& loc) {
    if (!worldCtx || !R::IsLive(worldCtx)) return;
    // SoundCue /Game/audio/effects/inventory_Cue -- THE native collect blip
    // (putObjectInventory2 plays it through PlaySound2D, vol 1.0 / pitch 1.1).
    // Resident on every peer via mainPlayer's import table.
    void* const cue = Found(sInventoryBlip);
    if (!cue) return;
    void* att = ResolveAttenuation();
    ue_wrap::engine::PlaySoundAtLocation(worldCtx, cue, loc, att, 1.0f, 1.1f);
    UE_LOGI("prop_sound: inventory blip at (%.0f, %.0f, %.0f)", loc.X, loc.Y, loc.Z);
}

}  // namespace coop::prop_sound
