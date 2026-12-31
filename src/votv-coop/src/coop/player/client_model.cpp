#include "coop/player/client_model.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/skin_effects.h"
#include "coop/player/skin_registry.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_skel_physics.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/cached_obj_ref.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>

namespace coop::client_model {

namespace {

// Per-name asset cache. A load MISS is remembered with a TIMESTAMP: re-probes
// are throttled (kMissRetryMs), never latched forever -- the forever-latch was
// the "peer sees my model with the wrong texture" field root: a
// skin applied EARLY on a joining machine (world still loading, pak mounting)
// could miss ONE load, latch `tried`, and render the mesh with no atlas for the
// whole session while the wearer's own machine (warm world) looked fine. A HIT
// is a CachedObjRef because the GC collects a pak asset nobody wears, and another
// object can then be born at its address in its slot: only the slot's serial tells
// the two apart. A stale hit re-loads instead of handing out the impostor.
struct CachedAsset {
    ue_wrap::CachedObjRef ref;
    bool     tried = false;
    uint64_t lastTryMs = 0;
    bool     missSaid = false;  // the miss was logged since the last hit or ForgetMisses
};

// An asset that did not load is asked for again after this long: a transient join-window miss heals in seconds. A
// name the installed list does not hold is never asked for.
constexpr uint64_t kMissRetryMs = 5000;

// The channel the game's sounds trace for occlusion (att_default's OcclusionTraceChannel, ECC_GameTraceChannel1): a hit
// between the ear and the source plays the sound quieter and through a low-pass filter. No game script traces it.
constexpr uint8_t kOcclusionChannel = 14;

// A body muffles no sound. A skin's mesh brings its own physics asset, posed by the look, and a driver's own body then
// stands between their ear and the engine.
void LetSoundThrough(void* const (&comps)[2]) {
    static const bool s_red = coop::config::ResolveFlag(::coop::config_registry::rows::skin_muffle_red);
    if (s_red) return;
    for (void* comp : comps)
        if (comp && !ue_wrap::engine::SetCollisionResponseToChannel(comp, kOcclusionChannel, 0))
            UE_LOGW("client_model: a body's occlusion response could not be set -- it can muffle the sounds behind it");
}

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

std::map<std::string, CachedAsset> g_meshCache;
std::map<std::string, CachedAsset> g_texCache;

std::wstring Widen(const std::string& ascii) {
    return std::wstring(ascii.begin(), ascii.end());  // names are validated ASCII
}

// A builtin kerfur skin's own asset path, else the pak's: package <name>, object as the installed list holds it. The
// package path disambiguates from a game mesh of the same object name (a converter pak splices into the kel-skin
// template and keeps that export's name).
std::wstring MeshPathOf(const std::string& name) {
    if (const wchar_t* builtin = coop::skins::BuiltinSkinPath(name)) return builtin;
    const coop::skins::SkinEntry* const entry = coop::skins::FindEntry(name);
    return entry ? L"/Game/Mods/VOTVCoop/" + Widen(entry->name) + L"." + entry->meshObject : std::wstring();
}

std::wstring TexturePathOf(const std::string& name) {
    const std::wstring w = Widen(name);
    return L"/Game/Mods/VOTVCoop/tex_" + w + L".tex_" + w;
}

// The path is built for a real probe alone: local_body asks each tick, and a hit or a kept miss builds no string.
void* ResolveCached(std::map<std::string, CachedAsset>& cache, const std::string& name,
                    std::wstring (*pathOf)(const std::string&), const char* what) {
    CachedAsset& c = cache[name];
    if (void* const held = c.ref.Get()) return held;
    if (c.ref.Raw()) {
        UE_LOGI("client_model: cached %s for skin '%s' was GC'd -- re-loading", what, name.c_str());
        c.ref.Reset();
        c.tried = false;  // the asset existed before; re-probe
    }
    const uint64_t now = NowMs();
    if (c.tried && (now - c.lastTryMs) < kMissRetryMs) return nullptr;  // known-missing: throttled
    c.tried = true;
    c.lastTryMs = now;
    void* const loaded = ue_wrap::asset_load::LoadObjectByPath(pathOf(name).c_str());
    c.ref.Set(loaded);
    if (loaded) {
        c.missSaid = false;
        UE_LOGI("client_model: skin '%s' %s ready (%p)", name.c_str(), what, loaded);
    } else if (!c.missSaid) {
        UE_LOGW("client_model: skin '%s' %s NOT loadable (listed, but its asset does not load)", name.c_str(), what);
        c.missSaid = true;
    }
    return loaded;
}

// A skin made of a skin file: this player's own, or the one the server gives out.
coop::file_skins::Answer AskBuilt(const std::string& name) {
    return coop::skins::IsHostSkin(name) ? coop::file_skins::AskServer(name) : coop::file_skins::Ask(name);
}

}  // namespace

bool IsNativeSkin(const std::string& name) {
    // Without case, as skin names compare.
    return name.empty() || ::_stricmp(name.c_str(), coop::skins::kNativeSkinName) == 0;
}

void* GetSkinMesh(const std::string& name) {
    if (coop::skins::IsBuiltSkin(name)) return AskBuilt(name).mesh;
    // A name the installed list does not hold is refused before any load: no cache row, no path built.
    if (IsNativeSkin(name) || !coop::skins::FindEntry(name)) return nullptr;
    // Builtin kerfur skins are the game's own kerfurOmegaV1_Skeleton bodies (no pak; materials ship with the mesh).
    return ResolveCached(g_meshCache, name, &MeshPathOf, "mesh");
}

void* GetSkinTexture(const std::string& name) {
    if (coop::skins::IsBuiltSkin(name)) return AskBuilt(name).texture;
    if (IsNativeSkin(name) || !coop::skins::FindEntry(name)) return nullptr;
    if (coop::skins::BuiltinSkinPath(name)) return nullptr;  // builtins carry their own materials
    return ResolveCached(g_texCache, name, &TexturePathOf, "texture");
}

Wearable CanWear(const std::string& name) {
    // Ships with the game: no pak to be missing.
    if (IsNativeSkin(name) || coop::skins::BuiltinSkinPath(name)) return Wearable::Yes;
    if (coop::skins::IsBuiltSkin(name)) return AskBuilt(name).state;
    // THE ATOMIC PAIR the apply insists on -- see ApplySkinToBody: a pak skin's mesh without
    // its atlas renders in the kel material, so the apply defers, and a gate that stopped at
    // the mesh would promise something the apply refuses.
    return GetSkinMesh(name) && GetSkinTexture(name) ? Wearable::Yes : Wearable::No;
}

bool CanWearSkin(const std::string& name) { return CanWear(name) == Wearable::Yes; }

void ForgetMisses() {
    for (std::map<std::string, CachedAsset>* cache : {&g_meshCache, &g_texCache})
        for (auto& [name, asset] : *cache)
            if (!asset.ref.Raw()) asset.tried = false, asset.missSaid = false;
}

bool ApplySkinToBody(void* mainPlayerActor, const std::string& name, void* nativeMesh) {
    namespace E = ue_wrap::engine;
    namespace Pup = ue_wrap::puppet;
    if (!mainPlayerActor) return false;

    void* comps[2] = { Pup::GetMeshPlayerVisibleComponent(mainPlayerActor),
                       Pup::GetNativeBodyMeshComponent(mainPlayerActor) };
    LetSoundThrough(comps);

    if (IsNativeSkin(name)) {
        if (!nativeMesh) {
            UE_LOGW("client_model: dr_kel apply on %p but no native mesh captured yet -- skipped",
                    mainPlayerActor);
            return false;
        }
        int done = 0;
        for (void* comp : comps) {
            if (!comp) continue;
            if (E::SetSkeletalMesh(comp, nativeMesh)) ++done;
            // Clear a previous skin's MID override so kel renders its own material.
            E::SetComponentMaterial(comp, 0, nullptr);
        }
        UE_LOGI("client_model: %p -> native dr_kel body (%d/2 slots, material override cleared)",
                mainPlayerActor, done);
        // Tear down a previous builtin skin's effect rig (face actor / light /
        // particles) -- dr_kel wears none.
        if (done > 0) coop::skin_effects::Apply(mainPlayerActor, name);
        return done > 0;
    }

    // A builtin kerfur skin goes on whole once its class is loaded: until then the body keeps what it wears.
    // LetSoundThrough above may run again on each retry, as it sets one collision response to the same value.
    if (coop::skin_effects::Waits(name)) return false;

    void* mesh = GetSkinMesh(name);
    if (!mesh) return false;  // pak missing here -- keep the current body (logged in resolver)
    // ATOMIC pair for pak skins: a pak skin's mesh without its atlas
    // texture is the "wrong texture / wrong UV" field report -- the mesh swap
    // landed and the tex miss cleared the slot-0 override, so the model rendered
    // in the kel material. Builtins carry their own materials (no tex by design);
    // for a pak skin, defer the WHOLE apply until both halves resolve -- the
    // caller keeps the previous body and the throttled retry heals the pair.
    if (!coop::skins::BuiltinSkinPath(name) && !GetSkinTexture(name)) {
        UE_LOGW("client_model: skin '%s' mesh ready but atlas tex not yet loadable -- "
                "deferring the apply (retry heals; no mesh-without-tex render)", name.c_str());
        return false;
    }
    int done = 0;
    for (void* comp : comps) {
        if (!comp) continue;
        if (E::SetSkeletalMesh(comp, mesh)) ++done;
    }
    // Slot-0 MID 'tex' override on both slots (inst_kel4_body is a MIC of
    // mat_object_sk whose diffuse is the 'tex' param -- no cooked material needed).
    // No texture (builtin kerfur skins carry their OWN materials) -> CLEAR the
    // slot-0 override instead, or a previous pak skin's MID atlas stays painted
    // over the builtin's material.
    int bound = 0;
    void* tex = GetSkinTexture(name);
    const bool file = coop::skins::IsBuiltSkin(name);
    for (void* comp : comps) {
        if (!comp) continue;
        if (tex) {
            // A file skin's instance is made of its mesh's own material, not of a previous skin's override.
            if (file) E::SetComponentMaterial(comp, 0, nullptr);
            void* mid = E::CreateDynamicMaterialInstance(comp, 0);
            if (mid && E::SetTextureParameterValue(mid, L"tex", tex)) ++bound;
        } else {
            E::SetComponentMaterial(comp, 0, nullptr);
        }
    }
    UE_LOGI("client_model: %p -> skin '%s' (mesh %d/2 slots, %s)",
            mainPlayerActor, name.c_str(), done,
            tex ? "atlas tex bound" : "own materials (override cleared)");
    // The skin is more than the mesh for builtin kerfur skins: rebuild the
    // variant's effect rig (RT face / alive glow / particles / step FX) --
    // AFTER the material override pass above so the rig's slot writes land on
    // the final material state. Non-builtins tear a previous rig down.
    if (done > 0) coop::skin_effects::Apply(mainPlayerActor, name);
    return done > 0;
}

}  // namespace coop::client_model
