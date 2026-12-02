// ue_wrap/engine/engine_procmesh.cpp -- see ue_wrap/engine/engine_procmesh.h.

#include "ue_wrap/engine/engine_procmesh.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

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

}  // namespace ue_wrap::engine::procmesh
