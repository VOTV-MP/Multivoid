// coop/skin_convert/skin_convert.h -- a GoldSrc player model (`.mdl`, version 10) made into a skin file
// (coop/skin_file/skin_file.h). The model is the player's own file on their own PC and is treated as a stranger's:
// every read is bounded, the work and the memory are bounded, and nothing of it reaches a path or a log line except
// numbers. Pure, any thread; the same input gives the same bytes on every PC. It talks to no network, engine or screen.
//
// The model is fitted by its joints: each of its bones gets a part of the body by its name, and each part is turned and
// stretched so that its joints lie on the player's. A foot is made lower or higher, within 0.6..1.2, to bring its sole
// to the floor; a shin with no foot bone ends on the floor with its lowest point. The model faces -y with z up, which is
// the format's own convention.

#pragma once

#include "coop/skin_file/skin_shape.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::skin_convert {

// The largest model, or `<name>T.mdl`, that is taken.
inline constexpr size_t kModelBytesMax = 32u << 20;

// What a skin file's title may be: the name filter's own answer, no space at either end, at most kTitleBytes bytes of
// UTF-8; `model` when nothing is left.
inline constexpr size_t kTitleBytes = 48;
std::string CleanTitle(const std::string& raw);
// Whether that cleaning leaves anything of `raw`: false for an empty title and for one of spaces alone.
bool HasTitle(const std::string& raw);

struct Options {
    std::string title;    // UTF-8, the file's name as the caller cleaned it; passed through the name filter here
    bool adult = false;
    // Read once a mesh, a picture and a picture row, every few triangles, and before the file is handed out. The PNG's
    // packing and the final check are not interrupted.
    const std::atomic<bool>* cancel = nullptr;
};

// `Size`, `Head` and `Work` are also words of the skin file's check, with other meanings: a caller keys on the pair
// (why, Result::check), not on RefusalWord alone.
enum class Refusal : uint8_t {
    None,
    Size,         // a file under 244 bytes or over 32 MB
    Head,         // not a version 10 model
    Broken,       // a count out of its bounds, or a read past the file
    Shape,        // a bone tree or a number that makes no body, or a part stretched out of 0.25..8
    NoTextures,   // neither the model nor the `<name>T.mdl` beside it holds pictures
    NoMesh,       // no triangle to show
    NoPelvis,     // no bone named for that part, on either side where it has sides
    NoSpine,
    NoHead,
    NoThigh,
    NoCalf,
    NoUpperArm,
    NoForearm,
    Work,         // its triangles cover too many rows of masked pictures to read
    Check,        // the made file is refused by the skin file's check; Result::check says by which rule
    Cancelled,
    NoMemory,
};

// What the conversion changed or left out, for the player.
struct Notes {
    uint32_t additiveTriangles = 0;   // left out: a see-through surface has no counterpart
    uint32_t clearTriangles = 0;      // left out: wholly transparent
    uint32_t holeTriangles = 0;       // kept, with a hole of the picture under them, filled with the colour round it
    uint32_t chromeTriangles = 0;     // kept, with a picture placed by the surface's facing
    uint32_t otherSubmodels = 0;      // bodyparts' further submodels, left out
    uint32_t otherSkins = 0;          // further skin families, left out
    uint32_t unroledPoints = 0;       // points of bones with no part anywhere up the tree; they follow the pelvis
    double shrink = 1.0;              // the pictures' side length against the model's, 1 = kept
    double largestStretch = 0.0;      // the largest along-scale of a part
    bool feetShortened = false;       // a foot was made lower to bring its sole to the floor
};

struct Result {
    coop::skin_file::Refusal check = coop::skin_file::Refusal::None;   // with Refusal::Check
    bool ofTextures = false;     // the refusal is of the bytes of `textures`
    std::vector<uint8_t> file;   // the .mvskin, empty when refused
    Notes notes;
};

// `textures` is the `<name>T.mdl` beside the model, or null; it is read only when the model holds no picture.
Refusal Convert(const uint8_t* mdl, size_t mdlSize, const uint8_t* textures, size_t texturesSize,
                const Options& options, Result& out);

// The refusal's word; with Refusal::Check the check's own word.
const char* RefusalWord(Refusal why, coop::skin_file::Refusal check);

// The boot selftest, on a model made by a formula in memory: it converts, passes the check, has its elbows on the
// player's, its faces outward and its picture's hole filled; with left and right names exchanged or its pictures apart it
// gives the same file, without feet it stands on the floor, cancelled it says so, and with one byte broken it is refused
// by that break's word, of its pictures' file or of the model. No file is read. Once per process.
bool RunSelftest();

}  // namespace coop::skin_convert
