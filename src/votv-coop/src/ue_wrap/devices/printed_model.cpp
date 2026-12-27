// ue_wrap/devices/printed_model.cpp -- see ue_wrap/devices/printed_model.h.

#include "ue_wrap/devices/printed_model.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_procmesh.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>
#include <iterator>

namespace ue_wrap::printed_model {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

struct ArrayWords {
    const uint8_t* data;
    int32_t num;
    int32_t max;
};

int32_t Off(void* obj, const wchar_t* name) {
    return obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
}
template <class T>
T At(const void* base, int32_t off, T dflt = T{}) {
    if (!base || off < 0) return dflt;
    T v{};
    std::memcpy(&v, static_cast<const uint8_t*>(base) + off, sizeof(v));
    return v;
}
template <class T>
T Get(void* obj, const wchar_t* name) {
    return At<T>(obj, Off(obj, name));
}

// A member of a Blueprint struct, found by the stable head of its name.
int32_t Member(void* st, const wchar_t* prefix) { return st ? R::FindPropertyOffsetByPrefix(st, prefix) : -1; }

int32_t CallInt(void* obj, const wchar_t* name) {
    void* const fn = obj ? R::FindDispatchFunctionCached(R::ClassOf(obj), name) : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(obj, f) ? f.Get<int32_t>(L"ReturnValue") : -1;
}

void* Screen() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* const w = Get<void*>(gm, L"printer");
    return w && R::IsLive(w) ? w : nullptr;
}

// The screen's text blocks its `info` writes.
constexpr const wchar_t* kScreenTexts[] = {L"txt_name", L"txt_coll", L"txt_verts", L"txt_secs"};

std::wstring BlockText(void* block) {
    const int32_t off = Off(block, L"Text");
    return off < 0 ? std::wstring() : ue_wrap::ftext_utils::FTextToString(static_cast<const uint8_t*>(block) + off);
}

}  // namespace

void* LoadedClass() {
    static CachedObjRef s_class;
    if (!s_class.Alive()) s_class.Set(ue_wrap::object_index::ClassByName(L"printedObject_C"));
    return s_class.Get();
}

bool IsObject(void* actor) {
    void* const cls = actor ? LoadedClass() : nullptr;
    return cls && R::ClassOf(actor) == cls;
}

void* Class() {
    if (void* const cls = R::FindClass(L"printedObject_C")) return cls;
    return ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/printedObject.printedObject_C");
}

void* Spawn(const std::wstring& name, const FVector& location, const FRotator& rotation) {
    void* const cls = Class();
    if (!cls) return nullptr;
    void* const a = E::BeginDeferredSpawn(cls, location, rotation);
    if (!a) return nullptr;
    const int32_t off = Off(a, L"name");
    if (off >= 0) ue_wrap::field_io::WriteFStringField(a, off, name);
    return E::FinishDeferredSpawn(a, location, rotation) ? a : nullptr;
}

void* Mesh(void* actor) {
    void* const m = actor && R::IsLive(actor) ? Get<void*>(actor, L"ProceduralMesh") : nullptr;
    return m && R::IsLive(m) ? m : nullptr;
}

bool Load(void* actor, bool configInfo) {
    void* const fn = actor ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"load") : nullptr;
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && f.Set<bool>(L"configInfo", configInfo) && ue_wrap::Call(actor, f);
}

bool Read(void* actor, State& out) {
    out = State{};
    if (!actor || !R::IsLive(actor)) return false;
    void* const cls = R::ClassOf(actor);
    out.loaded = Get<uint8_t>(actor, L"loaded") != 0;
    out.edible = Get<uint8_t>(actor, L"edible") != 0;
    out.toggleLight = Get<uint8_t>(actor, L"toggleLight") != 0;
    out.hasLight = Get<void*>(actor, L"lightComponent") != nullptr;
    out.bites = Get<int32_t>(actor, L"bites");
    if (void* const mesh = Mesh(actor)) {
        out.sections = E::procmesh::Sections(mesh);
        const int32_t hulls = Off(mesh, L"CollisionConvexElems");
        if (hulls >= 0) out.hulls = At<ArrayWords>(mesh, hulls).num;
    }
    const int32_t data = R::FindPropertyOffset(cls, L"multisectionData");
    void* const st = R::PropertyInnerStruct(cls, L"multisectionData");
    if (data < 0 || !st) return false;
    const uint8_t* const base = static_cast<const uint8_t*>(actor) + data;
    const int32_t names = Member(st, L"sectionNames_");
    if (names >= 0) out.sectionNames = ue_wrap::field_io::ReadFStringArrayField(base, names);
    const ArrayWords tex = At<ArrayWords>(base, Member(st, L"textures_diffuse_"));
    for (int32_t i = 0; tex.data && i < tex.num && i < 64; ++i) {
        void* const t = At<void*>(tex.data, i * static_cast<int32_t>(sizeof(void*)));
        const bool live = t && R::IsLive(t);
        out.diffuseSizes.push_back(live ? CallInt(t, L"Blueprint_GetSizeX") : 0);
        const int32_t filter = live ? Off(t, L"Filter") : -1;
        out.diffuseFilters.push_back(filter >= 0 ? At<uint8_t>(t, filter) : -1);
    }
    const ArrayWords filters = At<ArrayWords>(base, Member(st, L"filters_diffuse_"));
    for (int32_t i = 0; filters.data && i < filters.num && i < 64; ++i) out.filtersDiffuse.push_back(filters.data[i]);
    out.isLamp = At<uint8_t>(base, Member(st, L"isLamp_")) != 0;
    out.lightToggleData = At<uint8_t>(base, Member(st, L"lightToggle_")) != 0;
    out.lampIntensity = At<float>(base, Member(st, L"lampIntensity_"));
    out.physicalMaterial = At<uint8_t>(base, Member(st, L"physicalMaterial_"));
    return true;
}

bool Import(const std::wstring& path, Imported& out) {
    out = Imported{};
    void* const lib = R::FindClassDefaultObject(L"RealTimeImportBPLibrary");
    void* const fn = lib ? R::FindDispatchFunctionCached(R::ClassOf(lib), L"LoadMeshFile") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid()) return false;
    std::wstring text = path;   // the callee reads our buffer for the call's length only
    const R::FString fs{text.data(), static_cast<int32_t>(text.size()) + 1, static_cast<int32_t>(text.size()) + 1};
    const bool set = f.Set<uint8_t>(L"fileType", 0) && f.Set<uint8_t>(L"directoryType", 1) &&
                     f.Set<R::FString>(L"FilePath", fs) && f.Set<uint8_t>(L"coordinateSystem", 0) &&
                     f.Set<bool>(L"autoDetectionNormalMap", true) && f.Set<bool>(L"useSRGB", true) &&
                     f.Set<bool>(L"createMipMaps", false) && f.Set<uint8_t>(L"rgbFormat", 0);
    if (!set || !ue_wrap::Call(lib, f)) return false;
    out.success = f.Get<bool>(L"success");
    const int32_t message = f.ParamOffset(L"successMessage");
    if (message >= 0) out.message = ue_wrap::field_io::ReadFStringAt(f.data(), message);

    // The answer's structs, laid out as the engine reflects them: model, mesh, material.
    void* const model = R::PropertyArrayInnerStruct(fn, L"modelStructs");
    void* const mesh = model ? R::PropertyArrayInnerStruct(model, L"meshStructs") : nullptr;
    void* const material = mesh ? R::PropertyInnerStruct(mesh, L"materialData") : nullptr;
    const int32_t models = f.ParamOffset(L"modelStructs");
    if (!material || models < 0) return false;
    const int32_t modelName = R::FindPropertyOffset(model, L"Name");
    const int32_t meshes = R::FindPropertyOffset(model, L"meshStructs");
    const int32_t geometry = R::FindPropertyOffset(mesh, L"geometryName");
    const int32_t vertices = R::FindPropertyOffset(mesh, L"Vertices");
    const int32_t triangles = R::FindPropertyOffset(mesh, L"Triangles");
    const int32_t data = R::FindPropertyOffset(mesh, L"materialData");
    const int32_t materialName = R::FindPropertyOffset(material, L"materialName");
    const int32_t textureName = R::FindPropertyOffset(material, L"TextureName");
    const int32_t diffuse = R::FindPropertyOffset(material, L"diffuse");
    if (modelName < 0 || meshes < 0 || geometry < 0 || vertices < 0 || triangles < 0 || data < 0 || materialName < 0 ||
        textureName < 0 || diffuse < 0)
        return false;
    const ArrayWords ms = At<ArrayWords>(f.data(), models);
    const int32_t modelStride = R::StructSize(model), meshStride = R::StructSize(mesh);
    for (int32_t i = 0; ms.data && i < ms.num && i < 64; ++i) {
        const uint8_t* const m = ms.data + static_cast<size_t>(i) * modelStride;
        const std::wstring name = ue_wrap::field_io::ReadFStringAt(m, modelName);
        const ArrayWords list = At<ArrayWords>(m, meshes);
        for (int32_t k = 0; list.data && k < list.num && k < 64; ++k) {
            const uint8_t* const g = list.data + static_cast<size_t>(k) * meshStride;
            const uint8_t* const mat = g + data;
            Section s;
            s.model = name;
            s.geometry = ue_wrap::field_io::ReadFStringAt(g, geometry);
            s.material = ue_wrap::field_io::ReadFStringAt(mat, materialName);
            s.texture = ue_wrap::field_io::ReadFStringAt(mat, textureName);
            // FColor is stored B, G, R, A.
            const uint8_t* const c = mat + diffuse;
            s.diffuse[0] = c[2];
            s.diffuse[1] = c[1];
            s.diffuse[2] = c[0];
            s.diffuse[3] = c[3];
            s.vertices = At<ArrayWords>(g, vertices).num;
            s.triangles = At<ArrayWords>(g, triangles).num / 3;
            out.sections.push_back(std::move(s));
        }
    }
    return true;
}

bool ScreenModel(std::wstring& name) {
    void* const screen = Screen();
    const int32_t off = Off(screen, L"currentName");
    if (off < 0) return false;
    name = ue_wrap::field_io::ReadFStringAt(screen, off);
    return true;
}

bool SetScreenModel(const std::wstring& name) {
    void* const screen = Screen();
    const int32_t off = Off(screen, L"currentName");
    return off >= 0 && ue_wrap::field_io::WriteFStringField(screen, off, name);
}

bool SetScreenPrinter(void* printer) {
    void* const screen = Screen();
    const int32_t off = Off(screen, L"printer");
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(screen) + off, &printer, sizeof(printer));
    return true;
}

void* ScreenPrinter() { return Get<void*>(Screen(), L"printer"); }

ScreenAt::ScreenAt(void* printer, bool keep) {
    if (!ScreenModel(name_)) return;
    was_ = ScreenPrinter();
    if (was_ && !R::IsLive(was_)) was_ = nullptr;
    wasIdx_ = was_ ? R::SlotOf(was_) : R::SlotId{};
    set_ = was_ != printer && SetScreenPrinter(printer) && !keep;
    for (size_t i = 0; set_ && i < std::size(kScreenTexts); ++i)
        texts_[i] = BlockText(Get<void*>(Screen(), kScreenTexts[i]));
}

ScreenAt::~ScreenAt() {
    if (!set_) return;
    if (was_ && !R::IsLiveAt(was_, wasIdx_)) was_ = nullptr;
    SetScreenPrinter(was_);
    SetScreenModel(name_);
    // The screen's own `info` writes the name and the counts of its printer's model, and the model's properties.cfg when
    // it is missing. The game calls it for a loaded model alone (`sumOfVerts` is empty after a failed or too big one), so
    // for any other printer the screen gets back the texts it had.
    void* const screen = Screen();
    const ArrayWords words = At<ArrayWords>(was_, Off(was_, L"sumOfVerts"));
    if (words.num > 0 && At<ArrayWords>(was_, Off(was_, L"meshName")).num > 1) {
        void* const fn = screen ? R::FindDispatchFunctionCached(R::ClassOf(screen), L"info") : nullptr;
        ue_wrap::ParamFrame f(fn);
        if (fn && f.valid() && f.SetRaw(L"totalVerts", &words, sizeof(words))) ue_wrap::Call(screen, f);
        return;
    }
    // `ownInput`: the game's own texts read back, which the log of our interface's strings must not take.
    for (size_t i = 0; i < std::size(kScreenTexts); ++i)
        E::SetWidgetText(Get<void*>(screen, kScreenTexts[i]), texts_[i].c_str(), true);
}

}  // namespace ue_wrap::printed_model
