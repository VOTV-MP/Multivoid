// ue_wrap/cooked/skeletal_mesh_package.h -- a cooked UE 4.27 SkeletalMesh package made field by field from a mesh in
// memory: the .uasset (the header) and the .uexp (the export). Nothing is copied from a game file; the objects it names
// (skeleton, material) are imports, paths only. One level of detail, one section, one or two bones a point.
//
// Layout knowledge: CUE4Parse (Apache-2.0) and UAssetAPI (MIT), see THIRD-PARTY-NOTICES.md, and measurements of cooked
// files. No line of the engine's own source went into it.
//
// Pure: no engine object, no global state, any thread. The same input gives the same bytes.

#pragma once

#include "ue_wrap/cooked/skeletal_mesh_data.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ue_wrap::skeletal_mesh_package {

struct References {
    std::string skeleton;     // "/Game/.../Asset"
    std::string material;     // "/Game/.../Asset", a MaterialInstanceConstant
    std::string objectName;   // the export's name inside the package
    std::string slotName;     // the material slot
};

struct Package {
    std::vector<uint8_t> uasset;
    std::vector<uint8_t> uexp;
};

// SHA-256 of a byte range; false when it could not be computed. The package's guid is made with it.
using Sha256Fn = bool (*)(const void* data, size_t len, uint8_t out[32]);

// Builds the package that will be loaded as `packagePath` ("/Game/..."). nullptr when built, with `out` filled; otherwise
// a short phrase for a log line, naming what is wrong with the input, with `out` empty.
const char* Build(const MeshData& mesh, const SkeletonData& skeleton, const References& references,
                  const std::string& packagePath, Sha256Fn sha256, Package& out);

}  // namespace ue_wrap::skeletal_mesh_package
