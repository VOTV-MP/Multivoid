// ue_wrap/world/dirthole_hole.cpp -- see ue_wrap/world/dirthole_hole.h.

#include "ue_wrap/world/dirthole_hole.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"

#include <cmath>
#include <cstring>
#include <string>

namespace ue_wrap::dirthole_hole {
namespace {

namespace R  = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace E  = ue_wrap::engine;

const wchar_t* const kClassNames[kClassCount] = {L"dirthole_C", L"dirthole_rake_C"};
const wchar_t* const kClassPaths[kClassCount] = {L"/Game/objects/dirthole.dirthole_C",
                                                  L"/Game/objects/dirthole_rake.dirthole_rake_C"};

// The two class names as the engine's own FNames, made once: a class compares by its name's index, so a world that reloads the class at a
// new address still matches, and no comparison renders a name.
R::FName g_names[kClassCount] = {};
bool g_namesMade = false;

bool MakeNames() {
    if (g_namesMade) return true;
    if (!ue_wrap::fname_utils::Resolved()) return false;
    for (int i = 0; i < kClassCount; ++i) g_names[i] = ue_wrap::fname_utils::StringToFName(kClassNames[i]);
    g_namesMade = true;
    return true;
}

int ClassIndexOfClass(void* cls) {
    if (!cls || !MakeNames()) return -1;
    const R::FName& n = R::NameOf(cls);
    for (int i = 0; i < kClassCount; ++i)
        if (n.ComparisonIndex == g_names[i].ComparisonIndex && n.Number == g_names[i].Number) return i;
    return -1;
}

// matType's offset on each of the two classes, found from the class itself so a spawn knows it before the actor exists.
struct MatTypeAt {
    void* cls = nullptr;
    int32_t off = -1;
};
MatTypeAt g_matType[kClassCount];

int32_t MatTypeOffset(int index, void* cls) {
    if (!cls || index < 0 || index >= kClassCount) return -1;
    MatTypeAt& m = g_matType[index];
    if (m.cls != cls) {
        m.cls = cls;
        m.off = R::FindPropertyOffset(cls, L"matType");
        if (m.off < 0) UE_LOGW("dirthole_hole: %ls declares no 'matType'", kClassNames[index]);
    }
    return m.off;
}

ue_wrap::CachedObjRef g_cls[kClassCount];   // the class each index resolved to (a class outlives worlds)
bool g_loadFailed[kClassCount] = {};        // the path load of a class failed: not asked again until ForgetFailedLoads

// A class kept already, else one the index resolves by name; one the level has not loaded (the rake's, until a rake was made) loads by
// its path, once per class.
void* ClassFor(int index) {
    if (index < 0 || index >= kClassCount) return nullptr;
    if (void* kept = g_cls[index].Get()) return kept;
    void* cls = OI::ClassByName(kClassNames[index]);
    if (!cls && !g_loadFailed[index]) {
        cls = ue_wrap::asset_load::LoadObjectByPath(kClassPaths[index]);
        if (!cls) g_loadFailed[index] = true;
    }
    if (cls) g_cls[index].Set(cls);
    return cls;
}

bool IsSurface(const std::wstring& name) { return name == L"sand" || name == L"dirt" || name == L"gravel" || name == L"grass"; }

}  // namespace

const wchar_t* ClassName(int index) { return index >= 0 && index < kClassCount ? kClassNames[index] : nullptr; }

int ClassIndexOf(void* actor) { return actor ? ClassIndexOfClass(R::ClassOf(actor)) : -1; }

bool Read(void* hole, Hole& out) {
    if (!hole || !R::IsLive(hole)) return false;
    const int cls = ClassIndexOf(hole);
    if (cls < 0) return false;
    out = Hole{};
    out.cls = cls;
    if (!E::TryGetActorLocation(hole, out.at) || !E::TryGetActorRotation(hole, out.rot)) return false;
    out.scale = E::GetActorScale3D(hole);
    const int32_t off = MatTypeOffset(cls, R::ClassOf(hole));
    int32_t mat = 0;
    if (off >= 0) std::memcpy(&mat, static_cast<const uint8_t*>(hole) + off, sizeof(mat));
    out.matType = mat;
    return true;
}

void* Spawn(const Hole& h) {
    void* const cls = ClassFor(h.cls);
    if (!cls) return nullptr;
    // A class with no matType is refused before any actor exists: a begun actor that is never finished would leak, and one that is
    // finished runs its reveal.
    const int32_t off = MatTypeOffset(h.cls, cls);
    if (off < 0) return nullptr;
    // The game's own collision handling for the hole (the dig's BeginDeferredActorSpawnFromClass takes 0, the class's default).
    void* const actor = E::BeginDeferredSpawn(cls, h.at, h.rot, 0, &h.scale);
    if (!actor) return nullptr;
    const int32_t mat = h.matType;
    std::memcpy(static_cast<uint8_t*>(actor) + off, &mat, sizeof(mat));
    return E::FinishDeferredSpawn(actor, h.at, h.rot, &h.scale) ? actor : nullptr;
}

void LiveHoles(std::vector<void*>& out) {
    for (int i = 0; i < kClassCount; ++i) {
        void* const cls = OI::ClassByName(kClassNames[i]);
        if (!cls) continue;
        // A class default object (Default__dirthole_C) is an instance of its class in the index and no hole: left out, as every other
        // walk of the index leaves it.
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__")) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
        }, &out);
    }
}

void ForgetFailedLoads() {
    for (bool& failed : g_loadFailed) failed = false;
}

GroundRead GroundAt(const ue_wrap::FVector& place) {
    GroundRead out;
    void* const ctx = E::GetWorldContext();
    if (!ctx) return out;
    const uint8_t kStatic = 0;   // EObjectTypeQuery1: WorldStatic, the object type the dig's own hit must have
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(ctx, {place.X, place.Y, place.Z + 100.f}, {place.X, place.Y, place.Z - 100.f}, &kStatic, 1,
                                           nullptr, 0, &hit))
        return out;
    out.verdict = Ground::Refused;
    if (!hit.blocked || !hit.physMaterial || !hit.component) return out;
    const std::wstring mat = R::ToString(R::NameOf(hit.physMaterial));
    if (!IsSurface(mat) || E::IsComponentSimulatingPhysics(hit.component)) return out;
    out.verdict = Ground::Takes;
    out.matType = mat == L"sand" ? 2 : mat == L"gravel" ? 1 : 0;
    out.point = hit.point;
    out.normal = hit.normal;
    return out;
}

namespace {

using V = ue_wrap::FVector;
float Dot(const V& a, const V& b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
V Cross(const V& a, const V& b) { return {a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X}; }
V Minus(const V& a, const V& b, float k) { return {a.X - k * b.X, a.Y - k * b.Y, a.Z - k * b.Z}; }
// The engine's Normalize leaves a vector this short as it is, so a degenerate axis stays finite.
V Unit(const V& v) {
    const float len2 = Dot(v, v);
    if (!(len2 > 1.0e-8f)) return v;
    const float inv = 1.f / std::sqrt(len2);
    return {v.X * inv, v.Y * inv, v.Z * inv};
}

}  // namespace

ue_wrap::FRotator DigRotation(const ue_wrap::FVector& forward, const ue_wrap::FVector& normal) {
    // MakeRotationFromAxes(Forward = cross(fwd, n), Right = fwd, Up = n): the engine orthonormalises the three, then reads the rotator
    // of the matrix whose rows they are.
    const V x = Unit(Cross(forward, normal));
    const V y = Unit(Minus(forward, x, Dot(forward, x)));
    V z = Minus(normal, x, Dot(normal, x));
    z = Unit(Minus(z, y, Dot(z, y)));
    constexpr float kDeg = 180.f / 3.14159265358979f;
    ue_wrap::FRotator r;
    r.Pitch = std::atan2(x.Z, std::sqrt(x.X * x.X + x.Y * x.Y)) * kDeg;
    r.Yaw = std::atan2(x.Y, x.X) * kDeg;
    // The roll: the Up and Right axes against the Right axis a zero-roll rotator of this yaw has, (-sin yaw, cos yaw, 0).
    const V right0{-std::sin(r.Yaw / kDeg), std::cos(r.Yaw / kDeg), 0.f};
    r.Roll = std::atan2(Dot(z, right0), Dot(y, right0)) * kDeg;
    return r;
}

}  // namespace ue_wrap::dirthole_hole
