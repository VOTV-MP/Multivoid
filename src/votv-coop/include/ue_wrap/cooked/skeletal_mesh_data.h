// ue_wrap/cooked/skeletal_mesh_data.h -- a mesh and its skeleton in memory, as the package writer takes them
// (ue_wrap/cooked/skeletal_mesh_package.h).

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ue_wrap::skeletal_mesh_package {

struct Influence {
    std::string_view bone;   // a name of the skeleton; the caller keeps the characters alive
    uint8_t weight = 0;      // of 255
};

struct MeshData {
    std::vector<std::array<float, 3>> positions;   // component space, centimetres
    std::vector<std::array<double, 3>> normals;    // unit
    std::vector<std::array<double, 2>> uvs;        // v down
    std::vector<std::array<uint32_t, 3>> triangles;   // written in this winding
    std::vector<std::array<Influence, 2>> influences;   // the two weights sum to 255; a second weight of 0 is no bone
};

struct Bone {
    std::string name;
    int parent = -1;   // the index of the parent, which stands before it; -1 for the first bone only
    std::array<float, 4> rotation{0, 0, 0, 1};   // local, x y z w
    std::array<float, 3> place{};                // local
    std::array<float, 3> scale{1, 1, 1};         // local
};
using SkeletonData = std::vector<Bone>;

}  // namespace ue_wrap::skeletal_mesh_package
