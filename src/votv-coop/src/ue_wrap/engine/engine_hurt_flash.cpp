// ue_wrap/engine/engine_hurt_flash.cpp -- see ue_wrap/engine/engine_hurt_flash.h.

#include "ue_wrap/engine/engine_hurt_flash.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace P = profile;
namespace R = reflection;
namespace WB = ue_wrap::whiteboard_draw;

// Half red, the picture still readable: a light picture turns red by losing green and blue, a dark one by the red added.
constexpr FLinearColor kKeep{0.65f, 0.3f, 0.3f, 1.f};
constexpr FLinearColor kAdd{0.15f, 0.f, 0.f, 1.f};
constexpr int32_t kTargetSide = 512;                  // a half-second flash needs no more, and caps the memory and draw
constexpr long long kSlowApplyUs = 1000;              // an apply over this is logged: a hit must not cost a frame

// The picture parameters of the body materials, by preference: `diffuse` is mat_simplePBR_sk's (keljoy).
struct PictureParam {
    const wchar_t* text;
    R::FName name;
};
PictureParam g_pictureParams[] = {{L"tex", {}}, {L"diffuse", {}}};

void* g_getNumMatFn = nullptr, *g_getMatFn = nullptr, *g_setMatFn = nullptr;
int32_t g_offOverrides = -1;  // UMeshComponent::OverrideMaterials

long long g_lastBuildUs = 0;
bool g_leavePicture = false;  // [dev] the drill's red

void ResolveMatFns() {
    if (g_offOverrides < 0)
        if (void* mesh = R::FindClass(L"MeshComponent")) g_offOverrides = R::FindPropertyOffset(mesh, L"OverrideMaterials");
    if (g_getNumMatFn && g_getMatFn && g_setMatFn) return;
    void* c = R::FindClass(L"PrimitiveComponent");
    if (!c) return;
    if (!g_getNumMatFn) g_getNumMatFn = R::FindFunction(c, L"GetNumMaterials");
    if (!g_getMatFn)    g_getMatFn    = R::FindFunction(c, L"GetMaterial");
    if (!g_setMatFn)    g_setMatFn    = R::FindFunction(c, L"SetMaterial");
}

bool MatsResolved() { return g_getNumMatFn && g_getMatFn && g_setMatFn && g_offOverrides >= 0; }

// The component's own override in `slot`, null where the mesh's material shows. GetMaterial answers what shows, which
// is no restore value: a mesh's own material written back as an override outlives the next skin change.
void* OwnOverride(void* comp, int32_t slot) {
    field_io::TArrayView overrides{};
    std::memcpy(&overrides, static_cast<const uint8_t*>(comp) + g_offOverrides, sizeof(overrides));
    if (!overrides.data || slot < 0 || slot >= overrides.num) return nullptr;
    return reinterpret_cast<void* const*>(overrides.data)[slot];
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

// The pin on a kept instance's picture, one per object while any flash holds it: two players in one pak skin share the
// atlas, and one restore must not unroot it under the other's flash. Null for an object another owner has rooted.
std::shared_ptr<GcPin> PicturePin(void* picture) {
    static std::vector<std::weak_ptr<GcPin>> pins;
    pins.erase(std::remove_if(pins.begin(), pins.end(), [](const std::weak_ptr<GcPin>& w) { return w.expired(); }),
               pins.end());
    for (const std::weak_ptr<GcPin>& w : pins)
        if (std::shared_ptr<GcPin> held = w.lock(); held && held->Raw() == picture) return held;
    if (R::InternalFlagsOf(picture) & R::slot_flags::RootSet) return nullptr;
    auto pin = std::make_shared<GcPin>(picture);
    pins.push_back(pin);
    return pin;
}

enum class Tinted { Done, NoPicture, NoTarget };

// The texture a dynamic instance shows under a picture parameter, `param` set to that parameter's name; null for none.
void* PictureOf(void* instance, const wchar_t*& param) {
    for (const PictureParam& p : g_pictureParams) {
        if (void* const picture = GetTextureParameterValue(instance, p.name)) {
            param = p.text;
            return picture;
        }
    }
    return nullptr;
}

// Paint `instance`'s picture, reddened, into a target of ours and set it in the picture's place; `entry` takes
// the target and, for an instance the slot keeps, the picture to put back. The instance is unchanged unless Done.
Tinted TintInstance(void* instance, void* world, bool kept, SavedMaterial& entry) {
    const wchar_t* param = nullptr;
    void* const picture = PictureOf(instance, param);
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
        entry.picturePin = PicturePin(picture);
    }
    if (WB::DrawTextureTinted(world, target, picture, width, height, kKeep, kAdd) != WB::DrawResult::Drawn ||
        (!g_leavePicture && !SetTextureParameterValue(instance, param, target))) {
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
        void* const own = OwnOverride(comp, i);
        SavedMaterial entry;
        entry.component.Set(comp);  // comp validated by the caller; orig and own fresh from it
        entry.index = i;
        entry.original.Set(own);    // what goes back on a slot given a new instance: its override, or none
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
        if (kept) entry.original.Set(orig);
        void* const instance = kept ? orig : CreateDynamicMaterialInstance(comp, i);
        const Tinted result = instance ? TintInstance(instance, world, kept, entry) : Tinted::NoTarget;
        if (result != Tinted::Done) {
            if (!kept && instance) SetSlot(comp, i, own);  // tinted whole or untouched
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

// [dev] The picture a material shows. Only a dynamic instance answers, so an asset's material is asked through a
// throwaway instance of itself, which is put on no slot.
void* ShownPicture(void* material, void* world) {
    void* instance = material;
    if (!IsDynamicInstance(material)) {
        static void* sFn = nullptr, *sLibrary = nullptr;
        if (!sFn) {
            if (void* cls = R::FindClass(L"KismetMaterialLibrary")) {
                sLibrary = R::FindClassDefaultObject(L"KismetMaterialLibrary");
                sFn = R::FindFunction(cls, L"CreateDynamicMaterialInstance");
            }
        }
        ParamFrame f(sFn);
        if (!f.valid() || !sLibrary) return nullptr;
        f.Set<void*>(L"WorldContextObject", world);
        f.Set<void*>(L"Parent", material);
        if (!Call(sLibrary, f)) return nullptr;
        instance = f.Get<void*>(L"ReturnValue");
    }
    const wchar_t* param = nullptr;
    return instance ? PictureOf(instance, param) : nullptr;
}

// [dev] One mesh's slots, appended to `out`.
void ReadComponent(void* comp, bool playerVisible, void* world, std::vector<HurtSlot>& out) {
    static void* sTarget = nullptr;
    static int32_t sParent = -1;
    if (!sTarget) sTarget = R::FindClass(L"TextureRenderTarget2D");
    if (sParent < 0)
        if (void* cls = R::FindClass(L"MaterialInstance")) sParent = R::FindPropertyOffset(cls, L"Parent");
    int32_t num = 0;
    { ParamFrame f(g_getNumMatFn); if (Call(comp, f)) num = f.Get<int32_t>(L"ReturnValue"); }
    for (int32_t i = 0; i < num && i < 16; ++i) {
        HurtSlot s;
        s.playerVisible = playerVisible;
        s.slot = i;
        { ParamFrame f(g_getMatFn); f.Set<int32_t>(L"ElementIndex", i); if (Call(comp, f)) s.material = f.Get<void*>(L"ReturnValue"); }
        s.ownOverride = OwnOverride(comp, i);
        if (s.material) {
            if (sParent >= 0 && IsDynamicInstance(s.material))
                std::memcpy(&s.parent, static_cast<const uint8_t*>(s.material) + sParent, sizeof(s.parent));
            s.picture = ShownPicture(s.material, world);
            void* const cls = s.picture ? R::ClassOf(s.picture) : nullptr;
            s.renderTarget = cls && sTarget && R::IsDescendantOfAny(cls, &sTarget, 1);
        }
        out.push_back(s);
    }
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

bool ApplyHurtTint(void* puppet, std::vector<SavedMaterial>& saved, const std::array<void*, 2>& outfits) {
    // Self-protecting: the caller is edge-gated, but the guard makes the API safe for any caller.
    if (!saved.empty()) return false;
    ResolveMatFns();
    ResolvePictureNames();
    void* const world = GetWorldContext();  // the GameInstance, so a pinned target anchors no world
    if (!puppet || !R::IsLive(puppet) || !world || !MatsResolved()) return false;  // no restore, no tint
    const auto start = std::chrono::steady_clock::now();
    std::vector<Built> built;
    Tally tally;
    TintComponent(PuppetVisibleMesh(puppet, P::off::ACharacter_Mesh), world, built, saved, tally);
    TintComponent(PuppetVisibleMesh(puppet, P::off::AmainPlayer_mesh_playerVisible), world, built, saved, tally);
    for (void* outfit : outfits)
        if (outfit && R::IsLive(outfit)) TintComponent(outfit, world, built, saved, tally);
    const long long us =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    g_lastBuildUs = us;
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
            // The slot's own override back, or null where it had none (and for a material since gone).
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

long long HurtTintLastBuildUs() { return g_lastBuildUs; }

bool ReadHurtSlots(void* puppet, std::vector<HurtSlot>& out) {
    out.clear();
    ResolveMatFns();
    ResolvePictureNames();
    void* const world = GetWorldContext();
    void* const native = PuppetVisibleMesh(puppet, P::off::ACharacter_Mesh);
    void* const visible = PuppetVisibleMesh(puppet, P::off::AmainPlayer_mesh_playerVisible);
    if (!world || !native || !visible || !MatsResolved()) return false;
    ReadComponent(native, false, world, out);
    ReadComponent(visible, true, world, out);
    return true;
}

void SetHurtTintLeavesPicture(bool leaves) { g_leavePicture = leaves; }

void ResolveHurtTintCalls() {
    ResolveMatFns();
    ResolvePictureNames();
    R::FindClass(L"MaterialInstanceDynamic");  // a found class is kept, so the first flash finds it at once
    WB::ResolveCalls();
}

}  // namespace ue_wrap::engine
