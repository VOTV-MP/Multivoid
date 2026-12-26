// coop/skin_file/skin_shape.h -- the parts a skin file's body is made of, the bones it may name, and the words of its
// check. The file itself is coop/skin_file/skin_file.h.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>

namespace coop::skin_file {

inline constexpr size_t kMaxBytes = 4194304;
inline constexpr int kUnitsPerCm = 64;

struct BoneRow {
    const char* name;
    float x, y, z;   // the reference place in component space, centimetres
};
// The bones a point may name, by number. Append only: the number is what a file holds.
inline constexpr BoneRow kBones[] = {
#include "coop/skin_file/skin_bones.inc"
};
inline constexpr int kBoneCount = static_cast<int>(std::size(kBones));
static_assert(kBoneCount == 43);

enum class Refusal : uint8_t {
    None,
    Size,      // not 1..4194304 bytes
    Head,      // not the magic, a version of 0 or the flags
    Newer,     // the magic, and a version above this build's
    Title,     // its length, or text a name may not be
    Counts,    // a count out of range, or the counts do not make the file's size
    Index,     // a triangle names no point, or a point is in no triangle
    Weight,    // a bone past the table, or weights that break the rule
    Normal,    // a normal not of length 125..129
    Place,     // a point outside the body's box
    Reach,     // a point too far from a bone that moves it
    Surface,   // more surface than a body has
    Lean,      // the surface lies too far from the bones that move it
    Work,      // the outline takes too many cells to draw
    Wall,      // one side's outline is too large
    NoBody,    // nothing stands where the player stands
    Picture,   // not a plain PNG: RGBA of 8 bits, IHDR, IDAT and IEND alone, 16..1024 a side, every pixel opaque
    NoJudgement,  // the machine lacked a hash or memory; never remembered as the file's fault
};
const char* RefusalName(Refusal why);

struct Point {
    int16_t x = 0, y = 0, z = 0;          // 1/64 cm
    int8_t nx = 0, ny = 0, nz = 0;
    uint8_t boneA = 0, boneB = 0;
    uint8_t weightA = 0;                  // bone B weighs 255 - weightA
    uint16_t u = 0, v = 0;                // of 65535
};
using Triangle = std::array<uint16_t, 3>;

// What the rules of the body counted, for a log line: -1 where the check did not get that far.
struct Measures {
    double surfaceM2 = -1;   // all triangles together
    int leanCm = -1;         // a point's distance to its bones, averaged over the surface
    int cells = -1;          // cells visited to draw the outline
    double mostM2 = -1;      // the largest of the six sides' outlines
    double lowShare = -1;    // the worst upright side's share of the core, lower half
    double upShare = -1;     // and upper half
};

}  // namespace coop::skin_file
