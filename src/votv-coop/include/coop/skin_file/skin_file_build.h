// coop/skin_file/skin_file_build.h -- a checked skin made into what the engine loads: a SkeletalMesh package on the
// game's own skeleton and body material, and the pak that holds it, under /Game/Mods/MVSkins/<the id, 64 hex digits>.
// Pure, any thread; the skeleton is given, read by the caller from the game's own Dr. Kel mesh, never from what a player
// wears. The picture is not part of it.

#pragma once

#include "coop/skin_file/skin_file.h"
#include "ue_wrap/cooked/skeletal_mesh_package.h"

#include <cstdint>
#include <vector>

namespace coop::skin_file {

struct Built {
    std::vector<uint8_t> uasset;
    std::vector<uint8_t> uexp;
    std::vector<uint8_t> pak;
};

// `skin` is one Check accepted. `skeleton` is held to the table by the places of the bones, not as a whole body: each
// bone of the table within 1 cm of its reference place, and every bone's rotation, place and scale finite. nullptr when
// built; otherwise why not, for a log line, with `out` empty.
const char* BuildPak(const Skin& skin, const ue_wrap::skeletal_mesh_package::SkeletonData& skeleton, Built& out);

}  // namespace coop::skin_file
