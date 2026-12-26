// ue_wrap/cooked/skeletal_mesh_export.cpp -- see skeletal_mesh_export.h. Constants whose meaning is not certain are
// marked where they are written.

#include "skeletal_mesh_export.h"

#include <algorithm>
#include <cmath>

namespace ue_wrap::cooked {

namespace {

namespace mesh_package = skeletal_mesh_package;
using Vec3 = std::array<double, 3>;

Vec3 Sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double Length(const Vec3& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

// A normal as stored from 4.20 on: the 0..255 form with every byte's top bit flipped. Ties round to even.
uint32_t PackedNormal(double x, double y, double z, double w) {
    const auto byteOf = [](double c) {
        const double q = std::nearbyint((c + 1.0) * 127.5);
        return static_cast<uint32_t>(q < 0.0 ? 0.0 : (q > 255.0 ? 255.0 : q));
    };
    return (byteOf(x) | byteOf(y) << 8 | byteOf(z) << 16 | byteOf(w) << 24) ^ 0x80808080u;
}

// TangentX (w unused) and TangentZ (the normal, w = +1 binormal sign), with no normal-map basis: X is normal x up, or
// normal x +Y where the normal is up.
void TangentPair(const Vec3& n, uint32_t out[2]) {
    Vec3 t = Cross(n, {0.0, 0.0, 1.0});
    if (Length(t) < 1e-4) t = Cross(n, {0.0, 1.0, 0.0});
    const double length = Length(t) + 1e-8;
    out[0] = PackedNormal(t[0] / length, t[1] / length, t[2] / length, 0.0);
    out[1] = PackedNormal(n[0], n[1], n[2], 1.0);
}

// World units per picture unit, each triangle weighted by the square root of its area. Read by texture streaming only.
double UvDensity(const mesh_package::MeshData& mesh) {
    double total = 0.0, weight = 0.0;
    for (const auto& t : mesh.triangles) {
        const auto point = [&](uint32_t i) {
            return Vec3{mesh.positions[i][0], mesh.positions[i][1], mesh.positions[i][2]};
        };
        const Vec3 a = point(t[0]);
        const double area = Length(Cross(Sub(point(t[1]), a), Sub(point(t[2]), a))) / 2.0;
        const auto& ua = mesh.uvs[t[0]];
        const auto& ub = mesh.uvs[t[1]];
        const auto& uc = mesh.uvs[t[2]];
        const double uvArea =
            std::fabs((ub[0] - ua[0]) * (uc[1] - ua[1]) - (uc[0] - ua[0]) * (ub[1] - ua[1])) / 2.0;
        if (area > 1e-8 && uvArea > 1e-10) {
            total += std::sqrt(area) * std::sqrt(area / uvArea);
            weight += std::sqrt(area);
        }
    }
    return weight != 0.0 ? total / weight : 1.0;
}

// ---- the tagged properties: name, type, size, index, what the type adds, no property guid, the value ----

void TagHead(Bytes& out, const char* name, const char* type, size_t size) {
    out.Name(name);
    out.Name(type);
    out.I32(static_cast<int32_t>(size));
    out.I32(0);   // array index
}

// The skeleton, one LODInfo element per level of detail (assumed: the engine looks LODInfo up by level) and the flag
// that says a colour buffer follows.
void WriteProperties(Bytes& out, int32_t skeletonImport) {
    TagHead(out, "Skeleton", "ObjectProperty", 4);
    out.U8(0);
    out.I32(skeletonImport);

    Bytes element(out.Names());   // one LODInfo element
    TagHead(element, "ScreenSize", "StructProperty", 8);
    element.Name("PerPlatformFloat");
    element.Zeros(16);
    element.U8(0);
    element.Flag(true);   // cooked
    element.F32(1.0f);
    TagHead(element, "LODHysteresis", "FloatProperty", 4);
    element.U8(0);
    element.F32(0.02f);
    element.Name("None");

    Bytes array(out.Names());   // the count, the inner tag, the elements
    array.I32(1);
    array.Name("LODInfo");
    array.Name("StructProperty");
    array.I32(static_cast<int32_t>(element.Size()));
    array.I32(0);
    array.Name("SkeletalMeshLODInfo");
    array.Zeros(16);
    array.U8(0);
    array.Raw(element.b.data(), element.Size());

    TagHead(out, "LODInfo", "ArrayProperty", array.Size());
    out.Name("StructProperty");
    out.U8(0);
    out.Raw(array.b.data(), array.Size());

    TagHead(out, "bHasVertexColors", "BoolProperty", 0);
    out.U8(1);   // the value stands in the tag
    out.U8(0);
    out.Name("None");
}

// The strip flags of a cooked buffer: the editor's data is stripped.
void Stripped(Bytes& out) {
    out.U8(1);
    out.U8(0);
}

// The bone list 0..count-1, as a section's bone map, the required bones and the active bones all are.
void AllBones(Bytes& out, size_t count) {
    out.I32(static_cast<int32_t>(count));
    for (size_t i = 0; i < count; ++i) out.U16(static_cast<uint16_t>(i));
}

// A resource array's head: the element size and the count.
void BulkHead(Bytes& out, int elementSize, size_t count) {
    out.I32(elementSize);
    out.I32(static_cast<int32_t>(count));
}

void WriteLod(Bytes& out, const mesh_package::MeshData& mesh, size_t boneCount, const ExportModel& model) {
    const size_t points = mesh.positions.size();
    const size_t indices = mesh.triangles.size() * 3;
    Stripped(out);
    out.Flag(false);   // cooked out
    out.Flag(true);    // inlined
    AllBones(out, boneCount);   // required

    out.I32(1);   // sections
    Stripped(out);
    out.I16(0);   // material
    out.I32(0);   // first index
    out.I32(static_cast<int32_t>(mesh.triangles.size()));
    out.Flag(false);   // recompute tangents
    out.U8(0);         // recompute tangent mask channel
    out.Flag(true);    // casts shadow
    out.U32(0);        // first point
    out.I32(0);        // cloth mapping
    AllBones(out, boneCount);
    out.I32(static_cast<int32_t>(points));
    out.I32(model.maxInfluences);
    out.I16(-1);     // cloth asset
    out.Zeros(16);   // cloth guid
    out.I32(-1);     // cloth asset level
    out.I32(0);      // duplicated vertices
    out.I32(0);      // duplicated vertex index
    out.Flag(false);   // disabled

    AllBones(out, boneCount);   // active

    const size_t sizeAt = out.Size();
    out.U32(0);   // the buffers' size, written below
    const size_t streamStart = out.Size();
    Stripped(out);
    const bool wide = points > 0xFFFF;
    out.U8(wide ? 4 : 2);
    BulkHead(out, wide ? 4 : 2, indices);
    for (const auto& t : mesh.triangles) {
        for (const uint32_t k : t) {
            if (wide) out.U32(k);
            else out.U16(static_cast<uint16_t>(k));
        }
    }

    out.I32(12);   // position stride
    out.I32(static_cast<int32_t>(points));
    BulkHead(out, 12, points);
    for (const auto& p : mesh.positions) {
        for (const float c : p) out.F32(c);
    }

    Stripped(out);
    out.I32(1);   // picture coordinate sets
    out.I32(static_cast<int32_t>(points));
    out.Flag(false);   // full precision coordinates
    out.Flag(false);   // high precision tangents
    BulkHead(out, 8, points);
    for (const uint32_t t : model.tangents) out.U32(t);
    BulkHead(out, 4, points);
    for (const uint16_t h : model.uvs) out.U16(h);

    Stripped(out);
    out.Flag(false);   // a variable number of bones a point
    out.U32(4);        // bones a point at most
    out.U32(static_cast<uint32_t>(4 * points));
    out.U32(static_cast<uint32_t>(points));
    out.Flag(false);   // 16-bit bone indices
    out.I32(1);
    out.I32(static_cast<int32_t>(model.weights.size()));
    out.Raw(model.weights.data(), model.weights.size());
    Stripped(out);
    out.I32(0);        // lookup points
    BulkHead(out, 4, 0);

    Stripped(out);
    out.I32(4);   // colour stride
    out.I32(static_cast<int32_t>(points));
    BulkHead(out, 4, points);
    for (size_t i = 0; i < points; ++i) out.U32(0xFFFFFFFFu);

    out.U8(2);   // adjacency index size
    BulkHead(out, 2, 0);
    out.I32(0);   // an empty map of extra weight profiles
    out.I32(0);   // an empty ray tracing blob
    out.Patch32(sizeAt, static_cast<int32_t>(out.Size() - streamStart));
}

}  // namespace

ExportModel MakeExportModel(const mesh_package::MeshData& mesh, const std::vector<std::array<int, 2>>& boneOf) {
    ExportModel model;
    const size_t points = mesh.positions.size();
    model.tangents.reserve(points * 2);
    model.uvs.reserve(points * 2);
    model.weights.assign(points * 8, 0);
    for (size_t i = 0; i < points; ++i) {
        const auto& n = mesh.normals[i];
        uint32_t pair[2];
        TangentPair({static_cast<float>(n[0]), static_cast<float>(n[1]), static_cast<float>(n[2])}, pair);
        model.tangents.push_back(pair[0]);
        model.tangents.push_back(pair[1]);
        model.uvs.push_back(HalfOf(static_cast<float>(mesh.uvs[i][0])));
        model.uvs.push_back(HalfOf(static_cast<float>(mesh.uvs[i][1])));
        const auto& in = mesh.influences[i];
        const int heavier = in[1].weight > in[0].weight ? 1 : 0;   // the heavier bone stands first
        const int count = in[1].weight != 0 ? 2 : 1;
        model.maxInfluences = std::max(model.maxInfluences, count);
        uint8_t* w = model.weights.data() + i * 8;
        for (int k = 0; k < count; ++k) {
            const int from = k == 0 ? heavier : 1 - heavier;
            w[k] = static_cast<uint8_t>(boneOf[i][from]);
            w[4 + k] = in[from].weight;
        }
    }
    Vec3 low{mesh.positions[0][0], mesh.positions[0][1], mesh.positions[0][2]};
    Vec3 high = low;
    for (const auto& p : mesh.positions) {
        for (int k = 0; k < 3; ++k) {
            low[k] = std::min(low[k], static_cast<double>(p[k]));
            high[k] = std::max(high[k], static_cast<double>(p[k]));
        }
    }
    Vec3 origin{};
    for (int k = 0; k < 3; ++k) {
        origin[k] = (low[k] + high[k]) / 2.0;
        model.origin[k] = static_cast<float>(origin[k]);
        model.extent[k] = static_cast<float>((high[k] - low[k]) / 2.0);
    }
    double radius = 0.0;
    for (const auto& p : mesh.positions) radius = std::max(radius, Length(Sub({p[0], p[1], p[2]}, origin)));
    model.radius = static_cast<float>(radius);
    model.uvDensity = static_cast<float>(UvDensity(mesh));
    return model;
}

size_t WriteExport(Bytes& out, const mesh_package::MeshData& mesh, const mesh_package::SkeletonData& skeleton,
                   const ExportModel& model, const ExportImports& imports, std::string_view slotName) {
    WriteProperties(out, imports.skeleton);
    out.Flag(false);   // no object guid
    Stripped(out);
    for (const float c : model.origin) out.F32(c);
    for (const float c : model.extent) out.F32(c);
    out.F32(model.radius);

    out.I32(1);   // materials
    out.I32(imports.material);
    out.Name(slotName);
    out.Flag(false);   // imported slot name serialized
    out.Flag(true);    // picture densities initialized
    out.Flag(false);   // override densities
    out.F32(model.uvDensity);
    for (int k = 0; k < 3; ++k) out.F32(0.0f);

    const int32_t bones = static_cast<int32_t>(skeleton.size());
    out.I32(bones);
    for (const auto& bone : skeleton) {
        out.Name(bone.name);
        out.I32(bone.parent);
    }
    out.I32(bones);
    for (const auto& bone : skeleton) {
        for (const float c : bone.rotation) out.F32(c);
        for (const float c : bone.place) out.F32(c);
        for (const float c : bone.scale) out.F32(c);
    }
    out.I32(bones);
    for (int32_t i = 0; i < bones; ++i) {
        out.Name(skeleton[i].name);
        out.I32(i);
    }
    out.Flag(true);   // cooked
    out.I32(1);       // levels of detail
    WriteLod(out, mesh, skeleton.size(), model);
    out.U8(1);    // inlined levels
    out.U8(1);    // levels that are never stripped
    out.I32(0);   // dummy objects
    const size_t payloadEnd = out.Size();
    out.U32(kPackageTag);
    return payloadEnd;
}

}  // namespace ue_wrap::cooked
