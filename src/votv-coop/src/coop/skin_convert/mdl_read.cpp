// coop/skin_convert/mdl_read.cpp -- see mdl_read.h. The layout: a header of 244 bytes with counts and offsets, bones
// of 112 bytes, textures of 80, bodyparts of 76, each naming submodels, each naming meshes of 20 bytes whose triangles
// are strips and fans of (point, normal, s, t).

#include "mdl_read.h"

#include <cmath>

namespace coop::skin_convert {

namespace {

constexpr size_t kFileMin = 244, kFileMax = kModelBytesMax;
constexpr int kBonesMax = 256, kBodypartsMax = 64, kTexturesMax = 256, kSubmodelsMax = 512, kSkinsMax = 512;
constexpr int kMeshesMax = 1024, kPointsMax = 100000, kFacesMax = 100000;
constexpr uint32_t kSideMax = 2048;
constexpr uint64_t kTexelsMax = 16000000;
constexpr float kNumberMax = 1e6f;
constexpr int64_t kBoneBytes = 112, kTextureBytes = 80, kBodypartBytes = 76, kMeshBytes = 20;
constexpr int32_t kMasked = 0x40, kChrome = 0x02, kAdditive = 0x20;

#define MDL_TRY(expression)                                                    \
    do {                                                                       \
        if (const Refusal why_ = (expression); why_ != Refusal::None) return why_; \
    } while (false)

Refusal Int(const View& file, int64_t at, int32_t& out) {
    return file.Read(at, out) ? Refusal::None : Refusal::Broken;
}

// An integer that must lie in low..high.
Refusal Count(const View& file, int64_t at, int low, int high, int32_t& out) {
    MDL_TRY(Int(file, at, out));
    return out >= low && out <= high ? Refusal::None : Refusal::Broken;
}

template <size_t N>
Refusal Numbers(const View& file, int64_t at, std::array<double, N>& out) {
    for (size_t i = 0; i < N; ++i) {
        float v = 0;
        if (!file.Read(at + static_cast<int64_t>(4 * i), v)) return Refusal::Broken;
        if (!(std::fabs(v) < kNumberMax)) return Refusal::Shape;   // a NaN fails the comparison too
        out[i] = v;
    }
    return Refusal::None;
}

bool IsModel(const View& file) {
    char magic[4] = {};
    int32_t version = 0;
    return file.Copy(0, 4, magic) && std::memcmp(magic, "IDST", 4) == 0 && file.Read(4, version) && version == 10;
}

Refusal Opened(const View& file) {
    if (file.Size() < kFileMin || file.Size() > kFileMax) return Refusal::Size;
    return IsModel(file) ? Refusal::None : Refusal::Head;
}

Refusal ReadBones(const View& file, Model& out) {
    int32_t count = 0, first = 0;
    MDL_TRY(Count(file, 140, 1, kBonesMax, count));
    MDL_TRY(Int(file, 144, first));
    if (!file.Has(first, count, kBoneBytes)) return Refusal::Broken;
    out.bones.resize(count);
    for (int i = 0; i < count; ++i) {
        const int64_t at = first + i * kBoneBytes;
        Bone& bone = out.bones[i];
        char name[32] = {};
        int32_t parent = 0;
        if (!file.Copy(at, sizeof(name), name) || !file.Read(at + 32, parent)) return Refusal::Broken;
        if (parent >= i) return Refusal::Shape;
        bone.parent = parent < 0 ? -1 : parent;
        bone.name.assign(name, strnlen(name, sizeof(name)));
        std::array<double, 6> value{};
        MDL_TRY(Numbers(file, at + 64, value));
        double sx, cx, sy, cy, sz, cz;
        SinCos(value[3], sx, cx);
        SinCos(value[4], sy, cy);
        SinCos(value[5], sz, cz);
        const Mat3 local{Vec3{cy * cz, sx * sy * cz - cx * sz, cx * sy * cz + sx * sz},
                         Vec3{cy * sz, sx * sy * sz + cx * cz, cx * sy * sz - sx * cz},
                         Vec3{-sy, sx * cy, cx * cy}};
        const Vec3 place{value[0], value[1], value[2]};
        if (bone.parent < 0) {
            bone.turn = local;
            bone.place = place;
        } else {
            const Bone& above = out.bones[bone.parent];
            bone.turn = Times(above.turn, local);
            bone.place = Add(Apply(above.turn, place), above.place);
        }
    }
    return Refusal::None;
}

Refusal ReadTextures(const View& file, Model& out) {
    int32_t count = 0, first = 0;
    MDL_TRY(Count(file, 180, 0, kTexturesMax, count));
    MDL_TRY(Int(file, 184, first));
    if (!file.Has(first, count, kTextureBytes)) return Refusal::Broken;
    uint64_t texels = 0;
    out.textures.clear();
    out.textures.reserve(count);
    for (int i = 0; i < count; ++i) {
        const int64_t at = first + i * kTextureBytes + 64;
        int32_t flags = 0, width = 0, height = 0, pixels = 0;
        MDL_TRY(Int(file, at, flags));
        MDL_TRY(Count(file, at + 4, 1, kSideMax, width));
        MDL_TRY(Count(file, at + 8, 1, kSideMax, height));
        MDL_TRY(Int(file, at + 12, pixels));
        texels += static_cast<uint64_t>(width) * height;
        if (texels > kTexelsMax) return Refusal::Broken;
        if (!file.Has(pixels, static_cast<uint64_t>(width) * height + 768, 1)) return Refusal::Broken;
        Texture texture;
        texture.masked = (flags & kMasked) != 0;
        texture.chrome = (flags & kChrome) != 0;
        texture.width = static_cast<uint32_t>(width);
        texture.height = static_cast<uint32_t>(height);
        texture.pixels = pixels;
        out.textures.push_back(texture);
    }
    out.pictures = file;
    return Refusal::None;
}

struct SkinTable {
    std::vector<int16_t> first;    // the first family: a mesh's reference to a texture
    std::vector<bool> additive;    // per texture
};

Refusal ReadSkins(const View& file, Model& out, SkinTable& skins) {
    int32_t refs = 0, families = 0, at = 0;
    MDL_TRY(Count(file, 192, 0, kSkinsMax, refs));
    MDL_TRY(Count(file, 196, 0, kSkinsMax, families));
    MDL_TRY(Int(file, 200, at));
    if (refs && families) {
        if (!file.Has(at, refs, 2)) return Refusal::Broken;
        skins.first.resize(refs);
        for (int i = 0; i < refs; ++i) file.Read(at + 2 * i, skins.first[i]);
    }
    out.otherSkins = families > 1 ? static_cast<uint32_t>(families - 1) : 0;
    // The additive flag lies with the texture's own record.
    int32_t first = 0;
    MDL_TRY(Int(file, 184, first));
    skins.additive.resize(out.textures.size());
    for (size_t i = 0; i < out.textures.size(); ++i) {
        int32_t flags = 0;
        MDL_TRY(Int(file, first + static_cast<int64_t>(i) * kTextureBytes + 64, flags));
        skins.additive[i] = (flags & kAdditive) != 0;
    }
    return Refusal::None;
}

// The strips and fans of one mesh. `walked` counts the bytes of all command lists read so far: more than the file
// holds means lists that overlap or do not end.
Refusal ReadMesh(const View& file, int64_t at, uint32_t pointBase, int32_t points, uint32_t normalBase,
                 int32_t normals, uint16_t texture, bool additive, uint64_t& walked, Model& out) {
    std::vector<Corner> strip;
    for (;;) {
        int16_t command = 0;
        if (!file.Read(at, command)) return Refusal::Broken;
        at += 2;
        const int count = command < 0 ? -static_cast<int>(command) : command;
        walked += 2 + 8 * static_cast<uint64_t>(count);
        if (walked > file.Size()) return Refusal::Broken;
        if (command == 0) return Refusal::None;
        if (!file.Has(at, count, 8)) return Refusal::Broken;
        strip.clear();
        for (int i = 0; i < count; ++i, at += 8) {
            std::array<int16_t, 4> v{};
            file.Read(at, v);
            if (v[0] < 0 || v[0] >= points || v[1] < 0 || v[1] >= normals) return Refusal::Broken;
            strip.push_back({pointBase + v[0], normalBase + v[1], v[2], v[3], texture});
        }
        for (size_t j = 2; j < strip.size(); ++j) {
            if (additive) {
                ++out.additive;
                continue;
            }
            if (command < 0) out.faces.push_back({strip[0], strip[j - 1], strip[j]});
            else if (j % 2 == 0) out.faces.push_back({strip[j - 2], strip[j - 1], strip[j]});
            else out.faces.push_back({strip[j - 1], strip[j - 2], strip[j]});
        }
        if (out.faces.size() + out.additive > kFacesMax) return Refusal::Broken;
    }
}

// The points or normals of a submodel: each with the bone it hangs on, turned into model space.
Refusal ReadCorners(const View& file, int64_t bones, int64_t values, int32_t count, bool isNormal, Model& out) {
    if (!file.Has(bones, count, 1) || !file.Has(values, count, 12)) return Refusal::Broken;
    std::vector<Vec3>& to = isNormal ? out.normals : out.points;
    std::vector<uint8_t>& toBone = isNormal ? out.normalBone : out.pointBone;
    if (to.size() + count > kPointsMax) return Refusal::Broken;
    for (int i = 0; i < count; ++i) {
        uint8_t bone = 0;
        file.Read(bones + i, bone);
        if (bone >= out.bones.size()) return Refusal::Broken;
        Vec3 value{};
        MDL_TRY(Numbers(file, values + 12 * static_cast<int64_t>(i), value));
        const Bone& on = out.bones[bone];
        Vec3 world = Apply(on.turn, value);
        if (isNormal) {
            const double length = Length(world);
            world = length > 1e-8 ? Vec3{world[0] / length, world[1] / length, world[2] / length} : Vec3{0, 0, 1};
        } else {
            world = Add(world, on.place);
        }
        to.push_back(world);
        toBone.push_back(bone);
    }
    return Refusal::None;
}

// `beside`: the pictures and `skins` were read from the `<name>T.mdl`.
Refusal ReadBody(const View& file, const SkinTable& skins, bool beside, const std::atomic<bool>* cancel, Model& out) {
    int32_t count = 0, first = 0;
    MDL_TRY(Count(file, 204, 1, kBodypartsMax, count));
    MDL_TRY(Int(file, 208, first));
    if (!file.Has(first, count, kBodypartBytes)) return Refusal::Broken;
    uint64_t walked = 0;
    for (int part = 0; part < count; ++part) {
        const int64_t at = first + part * kBodypartBytes;
        int32_t submodels = 0, model = 0;
        MDL_TRY(Count(file, at + 64, 0, kSubmodelsMax, submodels));
        if (submodels == 0) continue;
        out.otherSubmodels += static_cast<uint32_t>(submodels - 1);
        MDL_TRY(Int(file, at + 72, model));   // the first submodel
        const int64_t m = model;
        int32_t meshes = 0, meshAt = 0, points = 0, pointBones = 0, pointAt = 0;
        int32_t normals = 0, normalBones = 0, normalAt = 0;
        MDL_TRY(Count(file, m + 72, 0, kMeshesMax, meshes));
        MDL_TRY(Int(file, m + 76, meshAt));
        MDL_TRY(Count(file, m + 80, 0, kPointsMax, points));
        MDL_TRY(Int(file, m + 84, pointBones));
        MDL_TRY(Int(file, m + 88, pointAt));
        MDL_TRY(Count(file, m + 92, 0, kPointsMax, normals));
        MDL_TRY(Int(file, m + 96, normalBones));
        MDL_TRY(Int(file, m + 100, normalAt));
        const auto pointBase = static_cast<uint32_t>(out.points.size());
        const auto normalBase = static_cast<uint32_t>(out.normals.size());
        MDL_TRY(ReadCorners(file, pointBones, pointAt, points, false, out));
        MDL_TRY(ReadCorners(file, normalBones, normalAt, normals, true, out));
        if (!file.Has(meshAt, meshes, kMeshBytes)) return Refusal::Broken;
        for (int i = 0; i < meshes; ++i) {
            if (cancel && cancel->load(std::memory_order_relaxed)) return Refusal::Cancelled;
            const int64_t mesh = meshAt + i * kMeshBytes;
            int32_t commands = 0, ref = 0;
            MDL_TRY(Int(file, mesh + 4, commands));
            MDL_TRY(Int(file, mesh + 8, ref));
            const bool listed = ref >= 0 && static_cast<size_t>(ref) < skins.first.size();
            const int texture = listed ? skins.first[ref] : ref;
            if (texture < 0 || static_cast<size_t>(texture) >= out.textures.size()) {
                out.ofSide = beside && listed;   // the table's own entry
                return Refusal::Broken;
            }
            MDL_TRY(ReadMesh(file, commands, pointBase, points, normalBase, normals,
                             static_cast<uint16_t>(texture), skins.additive[texture], walked, out));
        }
    }
    return out.faces.empty() ? Refusal::NoMesh : Refusal::None;
}

}  // namespace

Refusal ReadModel(const View& main, const View& side, const std::atomic<bool>* cancel, Model& out) {
    MDL_TRY(Opened(main));
    MDL_TRY(ReadBones(main, out));
    MDL_TRY(ReadTextures(main, out));
    const bool beside = out.textures.empty() && side.Size();
    if (beside) {
        out.ofSide = true;   // until its table is read, what refuses is the side's
        MDL_TRY(Opened(side));
        MDL_TRY(ReadTextures(side, out));
    }
    if (out.textures.empty()) {
        out.ofSide = false;   // neither holds a picture
        return Refusal::NoTextures;
    }
    SkinTable skins;
    MDL_TRY(ReadSkins(beside ? side : main, out, skins));
    out.ofSide = false;
    return ReadBody(main, skins, beside, cancel, out);
}

#undef MDL_TRY

}  // namespace coop::skin_convert
