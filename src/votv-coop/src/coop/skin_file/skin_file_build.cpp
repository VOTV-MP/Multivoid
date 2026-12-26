// coop/skin_file/skin_file_build.cpp -- see coop/skin_file/skin_file_build.h.

#include "coop/skin_file/skin_file_build.h"

#include "coop/net/sha256.h"
#include "ue_wrap/cooked/pak_file.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <string>

namespace coop::skin_file {

namespace {

namespace mesh_package = ue_wrap::skeletal_mesh_package;

constexpr const char* kBodyChanged = "the game's body has changed";
constexpr const char* kNoMemory = "not enough memory to build it";
constexpr double kBoneSlackCm = 1.0;

struct Quat {
    double x, y, z, w;
};
struct Vec {
    double x, y, z;
};

Quat Turn(const Quat& a, const Quat& b) {   // b, then a
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Vec Turned(const Quat& q, const Vec& v) {
    const Vec t{2 * (q.y * v.z - q.z * v.y), 2 * (q.z * v.x - q.x * v.z), 2 * (q.x * v.y - q.y * v.x)};
    return {v.x + q.w * t.x + (q.y * t.z - q.z * t.y), v.y + q.w * t.y + (q.z * t.x - q.x * t.z),
            v.z + q.w * t.z + (q.x * t.y - q.y * t.x)};
}

// Every number of a bone goes into the package, whether the table names the bone or not.
bool Finite(const mesh_package::Bone& bone) {
    const auto finite = [](float v) { return std::isfinite(v); };
    return std::all_of(bone.rotation.begin(), bone.rotation.end(), finite) &&
           std::all_of(bone.place.begin(), bone.place.end(), finite) &&
           std::all_of(bone.scale.begin(), bone.scale.end(), finite);
}

// Whether the skeleton's numbers are finite and its composed reference pose has every bone of the table where the table
// says it is.
bool SkeletonHolds(const mesh_package::SkeletonData& skeleton) {
    if (!std::all_of(skeleton.begin(), skeleton.end(), Finite)) return false;
    struct World {
        Quat turn;
        Vec place, scale;
    };
    std::vector<World> world(skeleton.size());
    for (size_t i = 0; i < skeleton.size(); ++i) {
        const mesh_package::Bone& bone = skeleton[i];
        World local{{bone.rotation[0], bone.rotation[1], bone.rotation[2], bone.rotation[3]},
                    {bone.place[0], bone.place[1], bone.place[2]},
                    {bone.scale[0], bone.scale[1], bone.scale[2]}};
        if (bone.parent >= 0) {
            if (static_cast<size_t>(bone.parent) >= i) return false;
            const World& p = world[bone.parent];
            const Vec out = Turned(p.turn, {p.scale.x * local.place.x, p.scale.y * local.place.y,
                                            p.scale.z * local.place.z});
            local.place = {p.place.x + out.x, p.place.y + out.y, p.place.z + out.z};
            local.turn = Turn(p.turn, local.turn);
            local.scale = {p.scale.x * local.scale.x, p.scale.y * local.scale.y, p.scale.z * local.scale.z};
        }
        world[i] = local;
    }
    for (const BoneRow& row : kBones) {
        size_t i = 0;
        while (i < skeleton.size() && skeleton[i].name != row.name) ++i;
        if (i == skeleton.size()) return false;
        const double dx = world[i].place.x - row.x, dy = world[i].place.y - row.y, dz = world[i].place.z - row.z;
        if (!(std::sqrt(dx * dx + dy * dy + dz * dz) <= kBoneSlackCm)) return false;
    }
    return true;
}

std::string Hex(const std::array<uint8_t, 32>& bytes) {
    static const char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const uint8_t b : bytes) {
        out.push_back(kDigits[b >> 4]);
        out.push_back(kDigits[b & 0xF]);
    }
    return out;
}

mesh_package::MeshData MeshOf(const Skin& skin) {
    mesh_package::MeshData mesh;
    const size_t points = skin.points.size();
    mesh.positions.reserve(points);
    mesh.normals.reserve(points);
    mesh.uvs.reserve(points);
    mesh.influences.reserve(points);
    for (const Point& p : skin.points) {
        constexpr float kUnit = kUnitsPerCm;
        mesh.positions.push_back({p.x / kUnit, p.y / kUnit, p.z / kUnit});
        const double length = std::sqrt(static_cast<double>(p.nx * p.nx + p.ny * p.ny + p.nz * p.nz));
        mesh.normals.push_back({p.nx / length, p.ny / length, p.nz / length});
        mesh.uvs.push_back({p.u / 65535.0, p.v / 65535.0});
        const uint8_t weightB = static_cast<uint8_t>(255 - p.weightA);
        mesh.influences.push_back({mesh_package::Influence{kBones[p.boneA].name, p.weightA},
                                   mesh_package::Influence{kBones[p.boneB].name, weightB}});
    }
    mesh.triangles.reserve(skin.triangles.size());
    for (const Triangle& t : skin.triangles) mesh.triangles.push_back({t[0], t[1], t[2]});
    return mesh;
}

// BuildPak's work; an allocation that fails throws. `out` is filled only at the end, by moves.
const char* Assemble(const Skin& skin, const mesh_package::SkeletonData& skeleton, Built& out) {
    if (!SkeletonHolds(skeleton)) return kBodyChanged;
    const std::string name = Hex(skin.id);
    const mesh_package::References references{
        "/Game/meshes/kerfurAnthro/sk/kerfurOmegaV1_Skeleton", "/Game/meshes/kel/4/inst_kel4_body",
        "kerfurOmega_KelSkin", "skin"};

    mesh_package::Package package;
    if (const char* wrong = mesh_package::Build(MeshOf(skin), skeleton, references, "/Game/Mods/MVSkins/" + name,
                                                &coop::net::Sha256, package))
        return wrong;
    const std::string stem = "VotV/Content/Mods/MVSkins/" + name;
    std::vector<uint8_t> pak;
    if (const char* wrong = ue_wrap::pak_file::Build(
            "../../../", {{stem + ".uasset", &package.uasset}, {stem + ".uexp", &package.uexp}}, pak))
        return wrong;
    out.uasset = std::move(package.uasset);
    out.uexp = std::move(package.uexp);
    out.pak = std::move(pak);
    return nullptr;
}

}  // namespace

const char* BuildPak(const Skin& skin, const mesh_package::SkeletonData& skeleton, Built& out) {
    out = {};
    try {
        return Assemble(skin, skeleton, out);
    } catch (const std::bad_alloc&) {
        out = {};
        return kNoMemory;
    }
}

}  // namespace coop::skin_file
