// coop/skin_convert/skin_write.cpp -- see skin_write.h.

#include "skin_write.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>

namespace coop::skin_convert {

namespace {

using coop::skin_file::Point;

constexpr size_t kNumbered = 65535;   // the most a count of the file holds
constexpr double kUnit = coop::skin_file::kUnitsPerCm;

struct CornerKey {
    uint32_t point, normal;
    int16_t s, t;
    uint16_t texture;
    bool operator<(const CornerKey& o) const {
        return std::tie(point, normal, s, t, texture) < std::tie(o.point, o.normal, o.s, o.t, o.texture);
    }
};

int16_t Position(double cm) {
    return static_cast<int16_t>(std::min(std::max(std::nearbyint(cm * kUnit), -32768.0), 32767.0));
}

uint16_t OfFull(double place, double side) {
    return static_cast<uint16_t>(std::min(std::max(std::nearbyint(place / side * 65535), 0.0), 65535.0));
}

Point MakePoint(const Model& model, const Fitted& fitted, const Atlas& atlas, const Corner& c) {
    Point p;
    const Vec3& at = fitted.points[c.point];
    p.x = Position(at[0]);
    p.y = Position(at[1]);
    p.z = Position(at[2]);
    const Vec3& n = fitted.normals[c.normal];
    p.nx = static_cast<int8_t>(std::nearbyint(n[0] * 127));
    p.ny = static_cast<int8_t>(std::nearbyint(n[1] * 127));
    p.nz = static_cast<int8_t>(std::nearbyint(n[2] * 127));
    p.boneA = fitted.pointBone[c.point];
    p.weightA = 255;
    const Texture& texture = model.textures[c.texture];
    const Slot& slot = atlas.slots[c.texture];
    // A chrome picture is placed by the way the surface faces, any other by the model's own pixels.
    double u = texture.chrome ? 0.5 + 0.5 * n[0] : static_cast<double>(c.s) / texture.width;
    double v = texture.chrome ? 0.5 - 0.5 * n[2] : static_cast<double>(c.t) / texture.height;
    u = std::min(std::max(u, 0.0), 1.0);
    v = std::min(std::max(v, 0.0), 1.0);
    p.u = OfFull(slot.x + u * slot.width, atlas.width);
    p.v = OfFull(slot.y + v * slot.height, atlas.height);
    return p;
}

// Whether the three rounded positions lie on a line.
bool Flat(const Point& a, const Point& b, const Point& c) {
    const int64_t ex = b.x - a.x, ey = b.y - a.y, ez = b.z - a.z;
    const int64_t fx = c.x - a.x, fy = c.y - a.y, fz = c.z - a.z;
    return ey * fz - ez * fy == 0 && ez * fx - ex * fz == 0 && ex * fy - ey * fx == 0;
}

// The engine's front faces run clockwise seen from outside in its left-handed numbers: true when more than half of the
// surface, measured against its own normals, runs the other way.
bool Inward(const std::vector<Point>& points, const std::vector<std::array<uint32_t, 3>>& faces) {
    double with = 0, all = 0;
    for (const auto& f : faces) {
        const Point &a = points[f[0]], &b = points[f[1]], &c = points[f[2]];
        const Vec3 cross = Cross(Vec3{double(b.x - a.x), double(b.y - a.y), double(b.z - a.z)},
                                 Vec3{double(c.x - a.x), double(c.y - a.y), double(c.z - a.z)});
        const Vec3 normal{(a.nx + b.nx + c.nx) / 3.0, (a.ny + b.ny + c.ny) / 3.0, (a.nz + b.nz + c.nz) / 3.0};
        const double d = Dot(cross, normal);
        if (d > 0) with += d;
        all += std::fabs(d);
    }
    return std::nearbyint(with / std::max(all, 1e-9) * 1000) / 1000 > 0.5;
}

void Push16(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

void Write(const std::string& title, bool adult, const std::vector<Point>& points,
           const std::vector<std::array<uint32_t, 3>>& faces, const std::vector<uint8_t>& picture,
           std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(16 + title.size() + points.size() * 16 + faces.size() * 6 + picture.size());
    for (const char c : {'M', 'V', 'S', 'K'}) out.push_back(static_cast<uint8_t>(c));
    Push16(out, 1);
    out.push_back(adult ? 1 : 0);
    out.push_back(static_cast<uint8_t>(title.size()));
    out.insert(out.end(), title.begin(), title.end());
    Push16(out, static_cast<uint32_t>(points.size()));
    Push16(out, static_cast<uint32_t>(faces.size()));
    Push16(out, static_cast<uint32_t>(picture.size()));
    Push16(out, static_cast<uint32_t>(picture.size() >> 16));
    for (const Point& p : points) {
        Push16(out, static_cast<uint16_t>(p.x));
        Push16(out, static_cast<uint16_t>(p.y));
        Push16(out, static_cast<uint16_t>(p.z));
        for (const uint8_t b : {static_cast<uint8_t>(p.nx), static_cast<uint8_t>(p.ny), static_cast<uint8_t>(p.nz),
                                p.boneA, p.boneB, p.weightA})
            out.push_back(b);
        Push16(out, p.u);
        Push16(out, p.v);
    }
    for (const auto& f : faces) {
        for (const uint32_t k : f) Push16(out, k);
    }
    out.insert(out.end(), picture.begin(), picture.end());
}

}  // namespace

Refusal WriteSkin(const Model& model, const Fitted& fitted, const Atlas& atlas, const std::vector<HoleShare>& holes,
                  const std::string& title, bool adult, const std::atomic<bool>* cancel, Notes& notes,
                  coop::skin_file::Refusal& check, std::vector<uint8_t>& out) {
    out.clear();
    notes.clearTriangles = notes.holeTriangles = notes.chromeTriangles = 0;
    // Ordered, not hashed: the file picks its own keys, and could put every one of them in one bucket.
    std::map<CornerKey, uint32_t> known;
    std::vector<Point> points;
    std::vector<std::array<uint32_t, 3>> faces;
    for (size_t f = 0; f < model.faces.size(); ++f) {
        if ((f & 1023) == 0 && cancel && cancel->load(std::memory_order_relaxed)) return Refusal::Cancelled;
        if (holes[f].all) {
            ++notes.clearTriangles;
            continue;
        }
        std::array<uint32_t, 3> ids{};
        for (int i = 0; i < 3; ++i) {
            const Corner& c = model.faces[f][i];
            const auto [at, fresh] = known.try_emplace({c.point, c.normal, c.s, c.t, c.texture},
                                                       static_cast<uint32_t>(points.size()));
            if (fresh) points.push_back(MakePoint(model, fitted, atlas, c));
            ids[i] = at->second;
        }
        if (Flat(points[ids[0]], points[ids[1]], points[ids[2]])) continue;
        faces.push_back(ids);
        notes.holeTriangles += holes[f].any ? 1 : 0;
        notes.chromeTriangles += model.textures[model.faces[f][0].texture].chrome ? 1 : 0;
    }
    if (faces.empty()) return Refusal::NoMesh;
    if (Inward(points, faces)) {
        for (auto& f : faces) std::swap(f[1], f[2]);
    }

    // Only the points a triangle names, in the order they were met.
    std::vector<uint32_t> number(points.size(), 0);
    for (const auto& f : faces) {
        for (const uint32_t k : f) number[k] = 1;
    }
    uint32_t kept = 0;
    for (size_t i = 0; i < points.size(); ++i) {
        if (!number[i]) continue;
        number[i] = kept;
        points[kept++] = points[i];
    }
    points.resize(kept);
    if (points.size() > kNumbered || faces.size() > kNumbered) {
        check = coop::skin_file::Refusal::Counts;
        return Refusal::Check;
    }
    for (auto& f : faces) {
        for (uint32_t& k : f) k = number[k];
    }
    Write(title, adult, points, faces, atlas.png, out);
    return Refusal::None;
}

}  // namespace coop::skin_convert
