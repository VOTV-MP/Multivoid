// coop/skin_convert/mdl_read.h -- a GoldSrc `.mdl` of version 10 read into numbers: the bones in their bind pose, the
// points and normals in model space, the triangles of each bodypart's first submodel, and where the pictures lie. The
// file is a stranger's: every offset and count lies inside it, or the model is refused. Private to coop/skin_convert.

#pragma once

#include "coop/skin_convert/skin_convert.h"

#include "skin_math.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::skin_convert {

// The one bounded view of an input file: offset and length are checked before any product is taken.
class View {
public:
    View() = default;
    View(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    size_t Size() const { return size_; }
    // Whether `count` items of `stride` bytes lie inside the file from `at`.
    bool Has(int64_t at, uint64_t count, uint64_t stride) const {
        if (at < 0 || static_cast<uint64_t>(at) > size_) return false;
        return stride == 0 || count <= (size_ - static_cast<uint64_t>(at)) / stride;
    }
    template <class T>
    bool Read(int64_t at, T& out) const {
        if (!Has(at, 1, sizeof(T))) return false;
        std::memcpy(&out, data_ + at, sizeof(T));
        return true;
    }
    // Copies `len` bytes from `at`.
    bool Copy(int64_t at, size_t len, void* out) const {
        if (!Has(at, len, 1)) return false;
        if (len) std::memcpy(out, data_ + at, len);
        return true;
    }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
};

struct Bone {
    std::string name;          // latin-1, only ever compared
    int parent = -1;
    Mat3 turn{};               // model space, the parents' applied
    Vec3 place{};
};

struct Corner {
    uint32_t point = 0, normal = 0;
    int16_t s = 0, t = 0;      // picture pixels
    uint16_t texture = 0;
};
using Face = std::array<Corner, 3>;

struct Texture {
    bool masked = false;       // palette index 255 is a hole
    bool chrome = false;
    uint32_t width = 0, height = 0;
    int64_t pixels = 0;        // where width * height indices lie in `pictures`, a 768 byte palette after them
};

struct Model {
    std::vector<Bone> bones;
    std::vector<Vec3> points, normals;               // model space; a normal of length 1
    std::vector<uint8_t> pointBone, normalBone;
    std::vector<Face> faces;                         // no additive ones
    std::vector<Texture> textures;
    View pictures;                                   // the input that holds the pictures
    uint32_t additive = 0, otherSubmodels = 0, otherSkins = 0;
    bool ofSide = false;                             // the refusal is of `side`'s bytes
};

// None and `out` filled, or the first thing wrong. `side` is the `<name>T.mdl`, empty when the caller has none.
Refusal ReadModel(const View& main, const View& side, const std::atomic<bool>* cancel, Model& out);

}  // namespace coop::skin_convert
