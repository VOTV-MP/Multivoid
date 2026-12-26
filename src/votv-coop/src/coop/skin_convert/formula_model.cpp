// coop/skin_convert/formula_model.cpp -- see coop/skin_convert/formula_model.h. The model stands about 72 units high, faces -y with z up,
// its arms out to the sides; no bone is turned, so a point's place in its bone is its place less the bone's.

#include "coop/skin_convert/formula_model.h"

#include <array>
#include <cstring>
#include <iterator>

namespace coop::skin_convert {

namespace {

struct FormulaBone {
    const char* name;
    int parent;
    float x, y, z;
};
constexpr FormulaBone kRig[] = {
    {"Bip01 Pelvis", -1, 0, 0, 40},       {"Bip01 Spine", 0, 0, 0, 46},       {"Bip01 Neck", 1, 0, 0, 60},
    {"Bip01 Head", 2, 0, 0, 64},          {"Bip01 L Thigh", 0, 3.5f, 0, 38},  {"Bip01 L Calf", 4, 3.5f, 0, 21},
    {"Bip01 L Foot", 5, 3.5f, 0, 3},      {"Bip01 R Thigh", 0, -3.5f, 0, 38}, {"Bip01 R Calf", 7, -3.5f, 0, 21},
    {"Bip01 R Foot", 8, -3.5f, 0, 3},     {"Bip01 L UpperArm", 1, 6.5f, 0, 58},
    {"Bip01 L Forearm", 10, 17, 0, 58},   {"Bip01 L Hand", 11, 27, 0, 58},    {"Bip01 R UpperArm", 1, -6.5f, 0, 58},
    {"Bip01 R Forearm", 13, -17, 0, 58},  {"Bip01 R Hand", 14, -27, 0, 58},
};

struct Box {
    int bone;
    float low[3], high[3];
};
constexpr Box kBoxes[] = {
    {0, {-5, -4, 37}, {5, 4, 43}},          {1, {-6, -5, 43}, {6, 5, 60}},         {2, {-2, -2, 60}, {2, 2, 64}},
    {3, {-4, -4, 64}, {4, 4, 72}},          {4, {1.5f, -2.5f, 21}, {5.5f, 2.5f, 38}},
    {5, {1.5f, -2.5f, 3}, {5.5f, 2.5f, 21}},                                        {6, {1.5f, -6, 0}, {5.5f, 2, 3}},
    {7, {-5.5f, -2.5f, 21}, {-1.5f, 2.5f, 38}},                                     {8, {-5.5f, -2.5f, 3}, {-1.5f, 2.5f, 21}},
    {9, {-5.5f, -6, 0}, {-1.5f, 2, 3}},     {10, {6.5f, -2, 56}, {17, 2, 60}},     {11, {17, -2, 56}, {27, 2, 60}},
    {12, {27, -2, 57}, {32, 2, 59}},        {13, {-17, -2, 56}, {-6.5f, 2, 60}},   {14, {-27, -2, 56}, {-17, 2, 60}},
    {15, {-32, -2, 57}, {-27, 2, 59}},
};

constexpr int kSide = 32;
constexpr size_t kHeaderBytes = 244;

using Bytes = std::vector<uint8_t>;

void Set32(Bytes& b, size_t at, int32_t v) { std::memcpy(&b[at], &v, 4); }
void Add16(Bytes& b, int v) {
    b.push_back(static_cast<uint8_t>(v));
    b.push_back(static_cast<uint8_t>(v >> 8));
}
void AddFloat(Bytes& b, float v) {
    uint8_t raw[4];
    std::memcpy(raw, &v, 4);
    b.insert(b.end(), raw, raw + 4);
}
// `n` zero bytes; where they begin.
size_t Grow(Bytes& b, size_t n) {
    b.resize(b.size() + n, 0);
    return b.size() - n;
}

Bytes Header() {
    Bytes b(kHeaderBytes, 0);
    std::memcpy(b.data(), "IDST", 4);
    Set32(b, 4, 10);
    return b;
}

// The picture's record and data, and the skin table: one reference, one family.
void AddPicture(Bytes& b, size_t* widthAt) {
    const size_t record = Grow(b, 80);
    Set32(b, 180, 1);
    Set32(b, 184, static_cast<int32_t>(record));
    std::memcpy(&b[record], "formula.bmp", 11);
    Set32(b, record + 64, 0x40);   // masked
    Set32(b, record + 68, kSide);
    Set32(b, record + 72, kSide);
    Set32(b, record + 76, static_cast<int32_t>(b.size()));
    if (widthAt) *widthAt = record + 68;
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const bool hole = x >= 8 && x < 14 && y >= 8 && y < 14;
            b.push_back(static_cast<uint8_t>(hole ? 255 : (x * 5 + y * 3) % 200));
        }
    }
    for (int i = 0; i < 256; ++i) {
        for (const int c : {i, 255 - i, 128}) b.push_back(static_cast<uint8_t>(c));
    }
    Set32(b, 192, 1);
    Set32(b, 196, 1);
    Set32(b, 200, static_cast<int32_t>(b.size()));
    Add16(b, 0);
    Add16(b, 0);
}

}  // namespace

FormulaModel MakeFormulaModel(bool split) {
    FormulaModel out;
    Bytes b = Header();
    Set32(b, 140, static_cast<int32_t>(std::size(kRig)));
    Set32(b, 144, static_cast<int32_t>(b.size()));
    for (size_t i = 0; i < std::size(kRig); ++i) {
        const FormulaBone& bone = kRig[i];
        const size_t at = Grow(b, 112);
        std::memcpy(&b[at], bone.name, std::strlen(bone.name));
        Set32(b, at + 32, bone.parent);
        const FormulaBone none{"", -1, 0, 0, 0};
        const FormulaBone& above = bone.parent < 0 ? none : kRig[bone.parent];
        const float place[3] = {bone.x - above.x, bone.y - above.y, bone.z - above.z};
        std::memcpy(&b[at + 64], place, sizeof(place));
        if (i == 1) {
            out.boneOneParent = at + 32;
            out.spineLetter = at + 6;
        }
        if (i == 2) out.boneTwoPlaceTop = at + 64 + 3;
        if (i == 4) out.thighLetter = at + 8;
    }
    if (split) {
        Bytes textures = Header();
        AddPicture(textures, nullptr);
        out.textures = std::move(textures);
    } else {
        AddPicture(b, &out.pictureWidth);
    }

    // Six faces a box, each its own four points and one normal.
    std::vector<uint8_t> pointBones, normalBones;
    Bytes points, normals, commands;
    for (const Box& box : kBoxes) {
        const FormulaBone& on = kRig[box.bone];
        const float origin[3] = {on.x, on.y, on.z};
        for (int face = 0; face < 6; ++face) {
            const int axis = face / 2, u = (axis + 1) % 3, v = (axis + 2) % 3;
            const bool far = face % 2 == 1;
            const int normal = static_cast<int>(normalBones.size());
            normalBones.push_back(static_cast<uint8_t>(box.bone));
            for (int k = 0; k < 3; ++k) AddFloat(normals, k == axis ? (far ? 1.0f : -1.0f) : 0.0f);
            Add16(commands, -4);   // a fan of four
            for (int i = 0; i < 4; ++i) {
                // Round the face, the other way on the far side so that all faces wind alike: inward, so that the converter
                // has to turn them.
                const int corner = far ? 3 - i : i;
                const bool highU = corner == 1 || corner == 2, highV = corner >= 2;
                float at[3];
                at[axis] = far ? box.high[axis] : box.low[axis];
                at[u] = highU ? box.high[u] : box.low[u];
                at[v] = highV ? box.high[v] : box.low[v];
                Add16(commands, static_cast<int>(pointBones.size()));
                Add16(commands, normal);
                Add16(commands, highU ? 30 : 2);
                Add16(commands, highV ? 30 : 2);
                pointBones.push_back(static_cast<uint8_t>(box.bone));
                for (int k = 0; k < 3; ++k) AddFloat(points, at[k] - origin[k]);
            }
        }
    }
    Add16(commands, 0);

    const size_t part = Grow(b, 76), model = Grow(b, 112), mesh = Grow(b, 20);
    Set32(b, 204, 1);
    Set32(b, 208, static_cast<int32_t>(part));
    Set32(b, part + 64, 1);
    Set32(b, part + 72, static_cast<int32_t>(model));
    Set32(b, model + 72, 1);
    Set32(b, model + 76, static_cast<int32_t>(mesh));
    const auto put = [&b](size_t at, const Bytes& data) {
        Set32(b, at, static_cast<int32_t>(b.size()));
        b.insert(b.end(), data.begin(), data.end());
    };
    Set32(b, model + 80, static_cast<int32_t>(pointBones.size()));
    put(model + 84, pointBones);
    put(model + 88, points);
    Set32(b, model + 92, static_cast<int32_t>(normalBones.size()));
    put(model + 96, normalBones);
    put(model + 100, normals);
    out.firstCornerPoint = b.size() + 2;
    put(mesh + 4, commands);
    out.model = std::move(b);
    return out;
}

}  // namespace coop::skin_convert
