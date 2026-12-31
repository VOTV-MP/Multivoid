// ue_wrap/actors/light_string.cpp -- see ue_wrap/actors/light_string.h.

#include "ue_wrap/actors/light_string.h"

#include "ue_wrap/actors/prop.h"  // GetActorSaveKeyString
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <cstring>

namespace ue_wrap::light_string {
namespace {

namespace R = reflection;

constexpr const wchar_t* kClass = L"xmaslight_C";

R::InstanceOffset g_fin{L"fin"};
R::InstanceOffset g_noLight{L"noLight"};
R::InstanceOffset g_positions{L"positions"};
R::InstanceOffset g_lights{L"lights"};

bool FlagAt(void* obj, R::InstanceOffset& field) {
    const int32_t off = obj ? field.Of(obj) : -1;
    return off >= 0 && static_cast<const uint8_t*>(obj)[off] != 0;   // a Blueprint's bool has a byte of its own
}

bool ArrayAt(void* obj, R::InstanceOffset& field, field_io::TArrayView& out) {
    const int32_t off = obj ? field.Of(obj) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return out.num >= 0 && (out.num == 0 || out.data);
}

void* LoadedClass() {
    if (void* const cls = object_index::ClassByName(kClass)) return cls;
    // The name is fixed here, in no message, so the load is of the game's own class (class_resolve::Load).
    const class_resolve::Resolved r =
        class_resolve::ResolveClass(kClass, class_resolve::AnyFamily(), class_resolve::Load::Immediate);
    return r.state == class_resolve::ClassState::Found ? r.cls : nullptr;
}

}  // namespace

void List(std::vector<void*>& out) {
    out.clear();
    void* const cls = object_index::ClassByName(kClass);
    if (!cls) return;
    object_index::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
        if (R::IsLive(obj) && !R::IsDefaultObject(obj)) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
}

bool IsFinished(void* string) { return FlagAt(string, g_fin); }
bool HasNoLight(void* string) { return FlagAt(string, g_noLight); }

std::wstring KeyOf(void* string) {
    const std::wstring key = prop::GetActorSaveKeyString(string);
    return key == L"None" ? std::wstring() : key;
}

std::wstring EnsureKey(void* string) {
    std::wstring key = KeyOf(string);
    if (!key.empty()) return key;
    void* const fn = string ? R::FindDispatchFunctionCached(R::ClassOf(string), L"getKey") : nullptr;
    if (!fn) return key;
    ParamFrame f(fn);
    if (f.valid()) Call(string, f);
    return KeyOf(string);
}

std::vector<FVector> Points(void* string) {
    field_io::TArrayView view{};
    std::vector<FVector> out;
    if (!ArrayAt(string, g_positions, view) || view.num == 0) return out;
    out.resize(static_cast<size_t>(view.num));
    std::memcpy(out.data(), view.data, out.size() * sizeof(FVector));
    return out;
}

int LightCount(void* string) {
    field_io::TArrayView view{};
    return ArrayAt(string, g_lights, view) ? view.num : -1;
}

void* Build(const std::wstring& key, bool noLight, const std::vector<FVector>& points) {
    if (key.empty() || points.size() < 2) return nullptr;
    void* const cls = LoadedClass();
    if (!cls) return nullptr;
    void* const add = R::FindDispatchFunctionCached(cls, L"addLight");
    void* const finish = R::FindDispatchFunctionCached(cls, L"finish");
    if (!add || !finish) return nullptr;
    void* const actor = engine::BeginDeferredSpawn(cls, points.front(), {});
    if (!actor) return nullptr;
    // Both before the points: addLight reads noLight, and a save cut in between must know the string by its key.
    const bool set = field_io::WriteBoolProperty(actor, L"noLight", noLight) &&
                     field_io::WriteNameProperty(actor, L"Key", key.c_str());
    if (!engine::FinishDeferredSpawn(actor, points.front(), {}) || !set) {
        engine::DestroyActor(actor);
        return nullptr;
    }
    for (const FVector& p : points) {
        ParamFrame f(add);   // the hit stays empty: a place other than zero is taken as the point itself
        if (!f.valid() || !f.Set<FVector>(L"loc", p) || !Call(actor, f)) {
            engine::DestroyActor(actor);
            return nullptr;
        }
    }
    ParamFrame f(finish);
    if (f.valid() && Call(actor, f) && R::IsLive(actor) && IsFinished(actor)) return actor;
    if (R::IsLive(actor)) engine::DestroyActor(actor);
    return nullptr;
}

}  // namespace ue_wrap::light_string
