// ue_wrap/cooked/skeletal_mesh_export.h -- the export of a SkeletalMesh package (the .uexp): the tagged properties, the
// bounds, the material slot, the reference skeleton and the one level of detail with its buffers. Private to
// ue_wrap/cooked; the mesh and the skeleton are those of ue_wrap/cooked/skeletal_mesh_data.h, already checked.

#pragma once

#include "package_bytes.h"
#include "ue_wrap/cooked/skeletal_mesh_data.h"

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ue_wrap::cooked {

// What the export holds that is computed from the mesh rather than copied from it.
struct ExportModel {
    std::vector<uint32_t> tangents;   // two a point: the tangent along X, then the normal
    std::vector<uint16_t> uvs;        // two half floats a point
    std::vector<uint8_t> weights;     // eight bytes a point: four bone indices, four weights
    std::array<float, 3> origin{};    // the box's middle
    std::array<float, 3> extent{};    // the box's half sides
    float radius = 0;                 // from the middle to the farthest point
    float uvDensity = 1;              // world units per picture unit
    int maxInfluences = 1;
};

// `boneOf` holds, for each point, the skeleton index of each of its two bones (the second 0 when it has none).
ExportModel MakeExportModel(const skeletal_mesh_package::MeshData& mesh,
                            const std::vector<std::array<int, 2>>& boneOf);

struct ExportImports {
    int32_t skeleton = 0;   // import indices, negative
    int32_t material = 0;
};

// Writes the whole export, its closing tag included. Returns the export's size, which the tag is not part of.
size_t WriteExport(Bytes& out, const skeletal_mesh_package::MeshData& mesh,
                   const skeletal_mesh_package::SkeletonData& skeleton, const ExportModel& model,
                   const ExportImports& imports, std::string_view slotName);

inline constexpr uint32_t kPackageTag = 0x9E2A83C1;

}  // namespace ue_wrap::cooked
