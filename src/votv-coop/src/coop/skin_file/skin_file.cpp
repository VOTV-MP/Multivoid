// coop/skin_file/skin_file.cpp -- see coop/skin_file/skin_file.h. The file's fields and the rules of the file, of each
// point and of the picture; the rules of the body as a shape are skin_body.cpp.

#include "coop/skin_file/skin_file.h"

#include "skin_body.h"

#include "coop/net/sha256.h"
#include "coop/object_content/formats/png.h"
#include "coop/object_content/formats/png_decode.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace coop::skin_file {

namespace {

namespace formats = coop::object_content::formats;
namespace png_decode = coop::object_content::formats::png_decode;

constexpr uint16_t kVersion = 1;
constexpr size_t kTitleMax = 48;
constexpr uint32_t kPointsMax = 20000, kTrianglesMax = 30000;
constexpr size_t kPointBytes = 16, kTriangleBytes = 6;
constexpr int kBoxX = 134 * kUnitsPerCm, kBoxY = 96 * kUnitsPerCm;
constexpr int kBoxBottom = -48 * kUnitsPerCm, kBoxTop = 240 * kUnitsPerCm;
constexpr int64_t kReachMax = 134 * kUnitsPerCm;
constexpr int kNormalMin = 125, kNormalMax = 129;
constexpr int kPictureMinSide = 16, kPictureMaxSide = 1024;

uint16_t Read16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t Read32(const uint8_t* p) { return Read16(p) | static_cast<uint32_t>(Read16(p + 2)) << 16; }

// Strict UTF-8 that the name filter gives back unchanged, with no space of any kind at either end.
bool TitleFits(const uint8_t* bytes, size_t len) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(reinterpret_cast<const char*>(bytes), len, &wide)) return false;
    if (wide.empty() || coop::text::FilterNameChars(wide) != wide) return false;
    uint32_t first = 0, last = 0;
    for (size_t i = 0; i < wide.size();) {
        uint32_t cp = 0;
        const size_t units = coop::text::DecodeCodepoint(wide, i, &cp);
        if (i == 0) first = cp;
        last = cp;
        i += units;
    }
    return !coop::text::IsSpaceSeparator(first) && !coop::text::IsSpaceSeparator(last);
}

bool WeightFits(const Point& p) {
    if (p.boneA >= kBoneCount || p.boneB >= kBoneCount || p.weightA < 128) return false;
    return p.weightA == 255 ? p.boneB == 0 : p.boneB != p.boneA;
}

bool NormalFits(const Point& p) {
    const int squared = p.nx * p.nx + p.ny * p.ny + p.nz * p.nz;
    return squared >= kNormalMin * kNormalMin && squared <= kNormalMax * kNormalMax;
}

bool InBox(const Point& p) {
    return std::abs(p.x) <= kBoxX && std::abs(p.y) <= kBoxY && p.z >= kBoxBottom && p.z <= kBoxTop;
}

// The whole part of the square root.
int64_t RootOf(int64_t squared) {
    int64_t root = static_cast<int64_t>(std::sqrt(static_cast<double>(squared)));
    while (root * root > squared) --root;
    while ((root + 1) * (root + 1) <= squared) ++root;
    return root;
}

int64_t DistanceToBone(const Point& p, int bone) {
    const BoneRow& row = kBones[bone];
    const int64_t dx = p.x - std::llround(static_cast<double>(row.x) * kUnitsPerCm);
    const int64_t dy = p.y - std::llround(static_cast<double>(row.y) * kUnitsPerCm);
    const int64_t dz = p.z - std::llround(static_cast<double>(row.z) * kUnitsPerCm);
    return RootOf(dx * dx + dy * dy + dz * dz);
}

// The structure and the chunk CRCs are walked before anything decodes the bytes.
Refusal JudgePicture(const uint8_t* png, size_t len) {
    coop::object_content::ObjectFacts facts;   // no size: a picture's own is the file's
    facts.boundBytes = static_cast<uint32_t>(len);
    if (formats::WalkPng(png, len, facts) != coop::object_content::FormatResult::Ok) return Refusal::Picture;
    png_decode::Image image;
    const png_decode::Refusal why = png_decode::Decode(png, len, image, kPictureMaxSide);
    if (why == png_decode::Refusal::Memory) return Refusal::NoJudgement;
    if (why != png_decode::Refusal::None || image.width < kPictureMinSide || image.height < kPictureMinSide)
        return Refusal::Picture;
    for (size_t i = 3; i < image.rgba.size(); i += 4) {
        if (image.rgba[i] != 255) return Refusal::Picture;
    }
    return Refusal::None;
}

// Check's rules; an allocation that fails throws.
Refusal Judge(const uint8_t* data, size_t size, Skin& out) {
    if (size < 1 || size > kMaxBytes) return Refusal::Size;
    if (size < 8 || std::memcmp(data, "MVSK", 4) != 0) return Refusal::Head;
    if (Read16(data + 4) > kVersion) return Refusal::Newer;   // its other fields are that build's to read
    if (Read16(data + 4) != kVersion || data[6] > 1) return Refusal::Head;
    const size_t titleLen = data[7];
    if (titleLen < 1 || titleLen > kTitleMax || size < 8 + titleLen || !TitleFits(data + 8, titleLen))
        return Refusal::Title;

    size_t at = 8 + titleLen;
    if (size < at + 8) return Refusal::Counts;
    const uint32_t pointCount = Read16(data + at), triangleCount = Read16(data + at + 2);
    const uint32_t pictureLen = Read32(data + at + 4);
    at += 8;
    if (pointCount < 3 || pointCount > kPointsMax || triangleCount < 1 || triangleCount > kTrianglesMax ||
        pictureLen < 1 ||
        at + static_cast<uint64_t>(kPointBytes) * pointCount + static_cast<uint64_t>(kTriangleBytes) * triangleCount +
                pictureLen !=
            static_cast<uint64_t>(size))
        return Refusal::Counts;

    const size_t shapeAt = at;
    std::vector<Point> points(pointCount);
    for (Point& p : points) {
        const uint8_t* b = data + at;
        p.x = static_cast<int16_t>(Read16(b));
        p.y = static_cast<int16_t>(Read16(b + 2));
        p.z = static_cast<int16_t>(Read16(b + 4));
        p.nx = static_cast<int8_t>(b[6]);
        p.ny = static_cast<int8_t>(b[7]);
        p.nz = static_cast<int8_t>(b[8]);
        p.boneA = b[9];
        p.boneB = b[10];
        p.weightA = b[11];
        p.u = Read16(b + 12);
        p.v = Read16(b + 14);
        at += kPointBytes;
    }
    std::vector<Triangle> triangles(triangleCount);
    for (Triangle& t : triangles) {
        for (int i = 0; i < 3; ++i) t[i] = Read16(data + at + 2 * i);
        at += kTriangleBytes;
    }
    const size_t shapeLen = at - shapeAt;

    std::vector<bool> used(pointCount, false);
    for (const Triangle& t : triangles) {
        for (const uint16_t k : t) {
            if (k >= pointCount) return Refusal::Index;
            used[k] = true;
        }
    }
    if (std::find(used.begin(), used.end(), false) != used.end()) return Refusal::Index;
    if (!std::all_of(points.begin(), points.end(), WeightFits)) return Refusal::Weight;
    if (!std::all_of(points.begin(), points.end(), NormalFits)) return Refusal::Normal;
    if (!std::all_of(points.begin(), points.end(), InBox)) return Refusal::Place;

    std::vector<int32_t> boneDistance(pointCount);
    for (size_t i = 0; i < pointCount; ++i) {
        const Point& p = points[i];
        const int64_t a = DistanceToBone(p, p.boneA);
        const int64_t b = p.weightA < 255 ? DistanceToBone(p, p.boneB) : 0;
        if (a > kReachMax || b > kReachMax) return Refusal::Reach;
        boneDistance[i] = static_cast<int32_t>((a * p.weightA + b * (255 - p.weightA)) / 255);
    }

    uint8_t seed[32];
    if (!coop::net::Sha256(data + shapeAt, shapeLen, seed)) return Refusal::NoJudgement;
    const Refusal body = JudgeBody(points, triangles, boneDistance, seed, out.measures);
    if (body != Refusal::None) return body;

    const uint8_t* picture = data + at;
    const Refusal pictured = JudgePicture(picture, pictureLen);
    if (pictured != Refusal::None) return pictured;

    if (!coop::net::Sha256(data, size, out.id.data())) return Refusal::NoJudgement;
    out.adult = (data[6] & 1) != 0;
    out.title.assign(reinterpret_cast<const char*>(data + 8), titleLen);
    out.points = std::move(points);
    out.triangles = std::move(triangles);
    out.picture.assign(picture, picture + pictureLen);
    return Refusal::None;
}

}  // namespace

bool Retitle(std::vector<uint8_t>& file, const std::string& title) {
    if (file.size() < 8 || std::memcmp(file.data(), "MVSK", 4) != 0 || title.empty() || title.size() > kTitleMax)
        return false;
    const size_t old = file[7];
    if (file.size() < 8 + old) return false;
    std::vector<uint8_t> out;
    out.reserve(file.size() - old + title.size());
    out.insert(out.end(), file.begin(), file.begin() + 8);
    out[7] = static_cast<uint8_t>(title.size());
    out.insert(out.end(), title.begin(), title.end());
    out.insert(out.end(), file.begin() + static_cast<std::ptrdiff_t>(8 + old), file.end());
    file = std::move(out);
    return true;
}

const char* RefusalName(Refusal why) {
    static const char* const kNames[] = {"None",   "Size",  "Head",    "Newer",   "Title",       "Counts",
                                         "Index",  "Weight", "Normal",  "Place",   "Reach",       "Surface",
                                         "Lean",   "Work",   "Wall",    "NoBody",  "Picture",     "NoJudgement"};
    static_assert(std::size(kNames) == static_cast<size_t>(Refusal::NoJudgement) + 1);
    const auto i = static_cast<size_t>(why);
    return i < std::size(kNames) ? kNames[i] : "?";
}

Refusal Check(const uint8_t* data, size_t size, Skin& out) {
    out = {};
    try {
        return Judge(data, size, out);
    } catch (const std::bad_alloc&) {
        out = {};
        return Refusal::NoJudgement;
    }
}

}  // namespace coop::skin_file
