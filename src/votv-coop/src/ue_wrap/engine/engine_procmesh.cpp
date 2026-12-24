// ue_wrap/engine/engine_procmesh.cpp -- see ue_wrap/engine/engine_procmesh.h.

#include "ue_wrap/engine/engine_procmesh.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <string>
#include <vector>

namespace ue_wrap::engine::procmesh {
namespace {

namespace R = ue_wrap::reflection;

// A TArray's three words as a parameter frame holds them: the callee copies the elements, so the buffer is ours and only
// has to outlive the call (the same rule as an FString parameter).
struct ArrayWords {
    void* data;
    int32_t num;
    int32_t max;
};
template <class T>
ArrayWords Words(std::vector<T>& v) {
    return ArrayWords{v.empty() ? nullptr : v.data(), static_cast<int32_t>(v.size()), static_cast<int32_t>(v.size())};
}

void* Fn(void* comp, const wchar_t* name) {
    return comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), name) : nullptr;
}

bool CallNone(void* comp, const wchar_t* name) {
    void* const fn = Fn(comp, name);
    ParamFrame f(fn);
    return fn && f.valid() && Call(comp, f);
}

// The layout of a procedural mesh's `LocalBounds`, resolved once per class: UProceduralMeshComponent keeps the box under
// that name, and the struct's own member names say which box it is, so the read follows them.
struct BoundsLayout {
    void* cls = nullptr;
    int32_t base = -1, a = -1, b = -1, valid = -1;
    bool minMax = false;
};

}  // namespace

bool Clear(void* proceduralMesh) {
    const bool a = CallNone(proceduralMesh, L"ClearAllMeshSections");
    const bool b = CallNone(proceduralMesh, L"ClearCollisionConvexMeshes");
    return a && b;
}

bool BuildBox(void* proceduralMesh, int32_t section, const FVector& centre, const FVector& half, bool collision) {
    if (!proceduralMesh) return false;
    // Each face: its outward normal and the two axes u, v with u x v = normal (the right-hand formula). The engine's frame
    // is left-handed, so seen from outside that quad runs clockwise, and its triangles are wound the other way round: the
    // engine's own box (UKismetProceduralMeshLibrary::GenerateBoxMesh) draws its top from (-X,+Y), (+X,+Y), (-X,-Y).
    struct Face {
        FVector n, u, v;
    };
    const FVector X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1}, mX{-1, 0, 0}, mY{0, -1, 0}, mZ{0, 0, -1};
    const Face faces[6] = {{X, Y, Z}, {mX, Z, Y}, {Y, Z, X}, {mY, X, Z}, {Z, X, Y}, {mZ, Y, X}};
    std::vector<FVector> verts, normals;
    std::vector<int32_t> tris;
    std::vector<FVector2D> uv;
    verts.reserve(24);
    for (const Face& f : faces) {
        const int32_t base = static_cast<int32_t>(verts.size());
        const float su[4] = {-1.f, 1.f, 1.f, -1.f}, sv[4] = {-1.f, -1.f, 1.f, 1.f};
        for (int k = 0; k < 4; ++k) {
            // The face's own centre is the normal scaled by the half extent along it; u and v span the half extents
            // across it, each axis' own (the axes are unit vectors along X, Y or Z).
            const FVector p{centre.X + f.n.X * half.X + f.u.X * su[k] * half.X + f.v.X * sv[k] * half.X,
                            centre.Y + f.n.Y * half.Y + f.u.Y * su[k] * half.Y + f.v.Y * sv[k] * half.Y,
                            centre.Z + f.n.Z * half.Z + f.u.Z * su[k] * half.Z + f.v.Z * sv[k] * half.Z};
            verts.push_back(p);
            normals.push_back(f.n);
            uv.push_back(FVector2D{su[k] > 0 ? 1.f : 0.f, sv[k] > 0 ? 1.f : 0.f});
        }
        for (int32_t i : {0, 2, 1, 0, 3, 2}) tris.push_back(base + i);
    }
    void* const fn = Fn(proceduralMesh, L"CreateMeshSection_LinearColor");
    ParamFrame f(fn);
    if (!fn || !f.valid()) {
        UE_LOGE("procmesh: CreateMeshSection_LinearColor does not resolve on this component");
        return false;
    }
    f.Set<int32_t>(L"SectionIndex", section);
    f.Set<ArrayWords>(L"Vertices", Words(verts));
    f.Set<ArrayWords>(L"Triangles", Words(tris));
    f.Set<ArrayWords>(L"Normals", Words(normals));
    f.Set<ArrayWords>(L"UV0", Words(uv));
    f.Set<bool>(L"bCreateCollision", false);
    if (!Call(proceduralMesh, f)) return false;
    if (!collision) return true;
    std::vector<FVector> corners;
    corners.reserve(8);
    for (int i = 0; i < 8; ++i)
        corners.push_back(FVector{centre.X + ((i & 1) ? half.X : -half.X), centre.Y + ((i & 2) ? half.Y : -half.Y),
                                  centre.Z + ((i & 4) ? half.Z : -half.Z)});
    void* const hull = Fn(proceduralMesh, L"AddCollisionConvexMesh");
    ParamFrame h(hull);
    if (!hull || !h.valid()) {
        UE_LOGE("procmesh: AddCollisionConvexMesh does not resolve on this component");
        return false;
    }
    h.Set<ArrayWords>(L"ConvexVerts", Words(corners));
    return Call(proceduralMesh, h);
}

int32_t Sections(void* proceduralMesh) {
    void* const fn = Fn(proceduralMesh, L"GetNumSections");
    ParamFrame f(fn);
    return fn && f.valid() && Call(proceduralMesh, f) ? f.Get<int32_t>(L"ReturnValue") : -1;
}

bool LocalBounds(void* comp, FVector& centre, FVector& half) {
    static BoundsLayout lay;
    static bool said = false;
    void* const cls = comp ? R::ClassOf(comp) : nullptr;
    if (!cls) return false;
    if (lay.cls != cls) {
        lay = BoundsLayout{};
        lay.cls = cls;
        std::wstring type;
        R::PropertyOffsetAndClass(cls, L"LocalBounds", lay.base, type);
        if (void* const st = lay.base >= 0 ? R::PropertyInnerStruct(cls, L"LocalBounds") : nullptr) {
            std::wstring t;
            if (R::PropertyOffsetAndClass(st, L"Min", lay.a, t) && R::PropertyOffsetAndClass(st, L"Max", lay.b, t)) {
                lay.minMax = true;
                R::PropertyOffsetAndClass(st, L"IsValid", lay.valid, t);
            } else if (!R::PropertyOffsetAndClass(st, L"Origin", lay.a, t) ||
                       !R::PropertyOffsetAndClass(st, L"BoxExtent", lay.b, t)) {
                lay.base = -1;
            }
        } else {
            lay.base = -1;
        }
        UE_LOGI("procmesh: a procedural mesh's LocalBounds is read as %s (property at +%d)",
                lay.base < 0 ? "nothing" : (lay.minMax ? "an FBox" : "an FBoxSphereBounds"), lay.base);
    }
    if (lay.base < 0) {
        if (!said) UE_LOGW("procmesh: a procedural mesh reflects no readable LocalBounds -- its bounds are read as none");
        said = true;
        return false;
    }
    const char* const box = static_cast<const char*>(comp) + lay.base;
    const FVector x = *reinterpret_cast<const FVector*>(box + lay.a);
    const FVector y = *reinterpret_cast<const FVector*>(box + lay.b);
    if (!lay.minMax) {
        centre = x;
        half = y;
        return true;
    }
    if (lay.valid >= 0 && !*(box + lay.valid)) return false;
    centre = FVector{(x.X + y.X) * 0.5f, (x.Y + y.Y) * 0.5f, (x.Z + y.Z) * 0.5f};
    half = FVector{(y.X - x.X) * 0.5f, (y.Y - x.Y) * 0.5f, (y.Z - x.Z) * 0.5f};
    return true;
}

}  // namespace ue_wrap::engine::procmesh
