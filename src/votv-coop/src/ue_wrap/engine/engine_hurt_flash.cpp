// ue_wrap/engine/engine_hurt_flash.cpp -- see ue_wrap/engine/engine_hurt_flash.h.

#include "ue_wrap/engine/engine_hurt_flash.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <utility>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;
namespace WB = ue_wrap::whiteboard_draw;

constexpr FLinearColor kLayer{0.35f, 0.f, 0.f, 0.5f};  // dark red at half strength: the picture reads through it
constexpr int32_t kTargetSide = 512;                  // a half-second flash needs no more, and caps the memory and draw
constexpr long long kSlowApplyUs = 1000;              // an apply over this is logged: a hit must not cost a frame

// The picture parameters of the body materials, by preference: `diffuse` is mat_simplePBR_sk's (keljoy).
struct PictureParam {
    const wchar_t* text;
    R::FName name;
};
PictureParam g_pictureParams[] = {{L"tex", {}}, {L"diffuse", {}}};

void* g_getNumMatFn = nullptr, *g_getMatFn = nullptr, *g_setMatFn = nullptr;

void ResolveMatFns() {
    if (g_getNumMatFn && g_getMatFn && g_setMatFn) return;
    void* c = R::FindClass(L"PrimitiveComponent");
    if (!c) return;
    if (!g_getNumMatFn) g_getNumMatFn = R::FindFunction(c, L"GetNumMaterials");
    if (!g_getMatFn)    g_getMatFn    = R::FindFunction(c, L"GetMaterial");
    if (!g_setMatFn)    g_setMatFn    = R::FindFunction(c, L"SetMaterial");
}

void ResolvePictureNames() {
    for (PictureParam& p : g_pictureParams)
        if (!p.name.ComparisonIndex) p.name = fname_utils::StringToFName(p.text);
}

bool IsDynamicInstance(void* m) {
    static void* sMid = nullptr;
    if (!sMid) sMid = R::FindClass(L"MaterialInstanceDynamic");
    void* cls = m ? R::ClassOf(m) : nullptr;
    return sMid && cls && R::IsDescendantOfAny(cls, &sMid, 1);
}

void SetSlot(void* comp, int32_t slot, void* material) {
    ParamFrame f(g_setMatFn);
    f.Set<int32_t>(L"ElementIndex", slot);
    f.Set<void*>(L"Material", material);
    Call(comp, f);
}

// The picture's own size, brought down to kTargetSide on its longer side.
void TargetSizeOf(void* picture, int32_t& width, int32_t& height) {
    if (!WB::TextureSize(picture, width, height)) {
        width = height = kTargetSide;
        return;
    }
    const int32_t longer = std::max(width, height);
    if (longer <= kTargetSide) return;
    width = std::max<int32_t>(1, static_cast<int32_t>(static_cast<int64_t>(width) * kTargetSide / longer));
    height = std::max<int32_t>(1, static_cast<int32_t>(static_cast<int64_t>(height) * kTargetSide / longer));
}

enum class Tinted { Done, NoPicture, NoTarget };

// Paint `instance`'s picture under the red layer into a target of ours and set it in the picture's place; `entry` takes
// the target and, for an instance the slot keeps, the picture to put back. The instance is unchanged unless Done.
Tinted TintInstance(void* instance, void* world, bool kept, SavedMaterial& entry) {
    void* picture = nullptr;
    const wchar_t* param = nullptr;
    for (const PictureParam& p : g_pictureParams) {
        picture = GetTextureParameterValue(instance, p.name);
        if (picture) {
            param = p.text;
            break;
        }
    }
    if (!picture) return Tinted::NoPicture;
    int32_t width = 0, height = 0;
    TargetSizeOf(picture, width, height);
    void* const target = WB::CreateTarget(world, width, height);
    if (!target) return Tinted::NoTarget;
    entry.target.Set(target);
    entry.targetPin.Pin(target);
    if (kept) {
        entry.param = param;
        entry.picture.Set(picture);
        // One already rooted (two instances over one atlas) is held by its owner, and a second pin is refused.
        if (!(R::InternalFlagsOf(picture) & R::slot_flags::RootSet)) entry.picturePin.Pin(picture);
    }
    if (WB::DrawTextureTinted(world, target, picture, width, height, kLayer) != WB::DrawResult::Drawn ||
        !SetTextureParameterValue(instance, param, target)) {
        WB::ReleaseTarget(target);
        return Tinted::NoTarget;
    }
    return Tinted::Done;
}

// What one distinct material came to in an apply, and the instance that shows the tint (null when it failed).
struct Built {
    void* material;
    void* instance;
    Tinted result;
};
struct Tally {
    int tinted = 0, noPicture = 0, targets = 0;
};

// Said once per material, not per hit: the skin's name is not known down here.
void SayNoPicture(void* material) {
    static std::vector<R::FName> said;
    const R::FName name = R::NameOf(material);
    for (const R::FName& n : said)
        if (n.ComparisonIndex == name.ComparisonIndex && n.Number == name.Number) return;
    said.push_back(name);
    UE_LOGI("hurt tint: material '%ls' has no picture parameter -- its slots are not tinted", R::ToString(name).c_str());
}

// Tint every slot of one body mesh, each distinct material built once across both meshes.
void TintComponent(void* comp, void* world, std::vector<Built>& built, std::vector<SavedMaterial>& saved, Tally& tally) {
    if (!comp) return;
    int32_t num = 0;
    { ParamFrame f(g_getNumMatFn); if (Call(comp, f)) num = f.Get<int32_t>(L"ReturnValue"); }
    for (int32_t i = 0; i < num && i < 16; ++i) {
        void* orig = nullptr;
        { ParamFrame f(g_getMatFn); f.Set<int32_t>(L"ElementIndex", i); if (Call(comp, f)) orig = f.Get<void*>(L"ReturnValue"); }
        if (!orig) continue;
        SavedMaterial entry;
        entry.component.Set(comp);  // comp validated by the caller; orig fresh from GetMaterial
        entry.index = i;
        entry.original.Set(orig);
        const auto seen = std::find_if(built.begin(), built.end(), [orig](const Built& b) { return b.material == orig; });
        if (seen != built.end()) {
            if (seen->result == Tinted::NoPicture) ++tally.noPicture;
            if (seen->result != Tinted::Done) continue;
            ++tally.tinted;
            if (seen->instance == orig) continue;  // the shared instance already shows the tint
            SetSlot(comp, i, seen->instance);
            saved.push_back(std::move(entry));
            continue;
        }
        // A dynamic instance is kept on its slot: the engine takes none as another's parent.
        const bool kept = IsDynamicInstance(orig);
        void* const instance = kept ? orig : CreateDynamicMaterialInstance(comp, i);
        const Tinted result = instance ? TintInstance(instance, world, kept, entry) : Tinted::NoTarget;
        if (result != Tinted::Done) {
            if (!kept && instance) SetSlot(comp, i, orig);  // tinted whole or untouched
            built.push_back({orig, nullptr, result});
            if (result == Tinted::NoPicture) {
                ++tally.noPicture;
                SayNoPicture(orig);
            } else {
                static bool sSaid = false;
                if (!sSaid) {
                    sSaid = true;
                    UE_LOGW("hurt tint: no instance or render target could be made or drawn for material '%ls' -- the "
                            "slot stays as it is (said once)", R::ToString(R::NameOf(orig)).c_str());
                }
            }
            continue;
        }
        built.push_back({orig, instance, result});
        ++tally.tinted;
        ++tally.targets;
        saved.push_back(std::move(entry));
    }
}

// The puppet's two visible body meshes (the native character mesh and the player-visible
// mesh): both render, and both carry the skin.
void* PuppetVisibleMesh(void* puppet, size_t off) {
    if (!puppet || !R::IsLive(puppet)) return nullptr;
    void* c = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(puppet) + off);
    return (c && R::IsLive(c)) ? c : nullptr;
}

}  // namespace

void* ResolveMaterialByName(const wchar_t* name) {
    if (!name) return nullptr;
    // A material instance constant first (most pak materials), then a base material, then an
    // any-class fallback.
    void* m = R::FindObject(name, P::name::MaterialInstanceConstantClassName);
    if (m && R::IsLive(m)) return m;
    m = R::FindObject(name, L"Material");
    if (m && R::IsLive(m)) return m;
    m = R::FindObject(name, nullptr);
    return (m && R::IsLive(m)) ? m : nullptr;
}

bool ApplyHurtTint(void* puppet, std::vector<SavedMaterial>& saved) {
    // Self-protecting: the caller is edge-gated, but the guard makes the API safe for any caller.
    if (!saved.empty()) return false;
    ResolveMatFns();
    ResolvePictureNames();
    void* const world = GetWorldContext();  // the GameInstance, so a pinned target anchors no world
    if (!puppet || !R::IsLive(puppet) || !world || !g_getNumMatFn || !g_getMatFn || !g_setMatFn) return false;
    const auto start = std::chrono::steady_clock::now();
    std::vector<Built> built;
    Tally tally;
    TintComponent(PuppetVisibleMesh(puppet, P::off::ACharacter_Mesh), world, built, saved, tally);
    TintComponent(PuppetVisibleMesh(puppet, P::off::AmainPlayer_mesh_playerVisible), world, built, saved, tally);
    const long long us =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    static bool sFirstSaid = false;
    if (!sFirstSaid || us > kSlowApplyUs) {
        sFirstSaid = true;
        UE_LOGI("hurt tint: applied -- %d slot(s) tinted, %d with no picture, %d target(s), %lld us", tally.tinted,
                tally.noPicture, tally.targets, us);
    }
    return !saved.empty();
}

void* PuppetBodyMaterial(void* puppet, bool playerVisible, int32_t slot) {
    void* comp = PuppetVisibleMesh(puppet, playerVisible ? P::off::AmainPlayer_mesh_playerVisible
                                                         : P::off::ACharacter_Mesh);
    ResolveMatFns();
    if (!comp || !g_getMatFn) return nullptr;
    ParamFrame f(g_getMatFn);
    f.Set<int32_t>(L"ElementIndex", slot);
    if (!Call(comp, f)) return nullptr;
    void* m = f.Get<void*>(L"ReturnValue");
    return (m && R::IsLive(m)) ? m : nullptr;
}

void RestoreHurtTint(std::vector<SavedMaterial>& saved) {
    ResolveMatFns();
    for (const SavedMaterial& s : saved) {
        if (s.param) {  // the slot kept its instance: only its picture goes back
            void* const instance = s.original.Get();
            void* const picture = s.picture.Get();
            if (instance && picture) SetTextureParameterValue(instance, s.param, picture);
        } else if (void* const comp = s.component.Get()) {
            // An asset's material, if gone, reverts the slot to the mesh's own with null.
            if (g_setMatFn) SetSlot(comp, s.index, s.original.Get());
        }
    }
    DiscardHurtTint(saved);  // after every slot, so no slot samples a released target
}

void DiscardHurtTint(std::vector<SavedMaterial>& saved) {
    for (const SavedMaterial& s : saved)
        if (void* const target = s.target.Get()) WB::ReleaseTarget(target);
    saved.clear();  // the destructors release the pins
}

void ResolveHurtTintCalls() {
    ResolveMatFns();
    ResolvePictureNames();
    R::FindClass(L"MaterialInstanceDynamic");  // a found class is kept, so the first flash finds it at once
    WB::ResolveCalls();
}

}  // namespace ue_wrap::engine
