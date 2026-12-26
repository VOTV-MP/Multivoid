// ue_wrap/cooked/skeletal_mesh_package.cpp -- see the header. The input check and the .uasset: the summary, the name
// table, the imports, the one export's entry and the dependency tables. The .uexp is skeletal_mesh_export.cpp.

#include "ue_wrap/cooked/skeletal_mesh_package.h"

#include "package_bytes.h"
#include "skeletal_mesh_export.h"

#include "miniz.h"

#include <array>
#include <map>

namespace ue_wrap::skeletal_mesh_package {

namespace {

using cooked::Bytes;

bool Ascii(std::string_view text) {
    for (const char c : text) {
        if (static_cast<unsigned char>(c) >= 0x80 || c == 0) return false;
    }
    return !text.empty();
}

// The rules of the input, and `boneOf`: the skeleton index of each point's two bones.
const char* CheckInput(const MeshData& mesh, const SkeletonData& skeleton, std::vector<std::array<int, 2>>& boneOf) {
    const size_t points = mesh.positions.size();
    if (points == 0 || mesh.normals.size() != points || mesh.uvs.size() != points ||
        mesh.influences.size() != points || mesh.triangles.empty())
        return "the mesh's arrays do not fit each other";
    if (skeleton.empty() || skeleton.size() > 256) return "a skeleton of 1 to 256 bones is needed";
    std::map<std::string_view, int> byName;
    for (int i = 0; i < static_cast<int>(skeleton.size()); ++i) {
        const Bone& bone = skeleton[i];
        if (!Ascii(bone.name) || !byName.emplace(bone.name, i).second) return "a bone's name is not plain or not alone";
        if (i == 0 ? bone.parent != -1 : (bone.parent < 0 || bone.parent >= i)) return "a bone stands before its parent";
    }
    for (const auto& t : mesh.triangles) {
        for (const uint32_t k : t) {
            if (k >= points) return "a triangle names a point that is not there";
        }
    }
    boneOf.assign(points, {0, 0});
    for (size_t i = 0; i < points; ++i) {
        const auto& in = mesh.influences[i];
        if (in[0].weight + in[1].weight != 255) return "a point's weights do not sum to 255";
        for (int k = 0; k < 2; ++k) {
            if (in[k].weight == 0) continue;
            const auto found = byName.find(in[k].bone);
            if (found == byName.end()) return "a point names a bone the skeleton lacks";
            boneOf[i][k] = found->second;
        }
    }
    return nullptr;
}

struct Import {
    std::string_view classPackage;
    std::string_view className;
    int32_t outer;
    std::string_view objectName;
};

struct Imports {
    std::vector<Import> rows;
    int32_t classIndex = 0, templateIndex = 0, skeleton = 0, material = 0;

    int32_t Add(std::string_view classPackage, std::string_view className, int32_t outer, std::string_view name) {
        rows.push_back({classPackage, className, outer, name});
        return -static_cast<int32_t>(rows.size());
    }
    int32_t Object(std::string_view className, std::string_view path) {
        const int32_t package = Add("/Script/CoreUObject", "Package", 0, path);
        return Add("/Script/Engine", className, package, path.substr(path.rfind('/') + 1));
    }
};

Imports MakeImports(const References& references) {
    Imports imports;
    const int32_t engine = imports.Add("/Script/CoreUObject", "Package", 0, "/Script/Engine");
    imports.classIndex = imports.Add("/Script/CoreUObject", "Class", engine, "SkeletalMesh");
    imports.templateIndex = imports.Add("/Script/Engine", "SkeletalMesh", engine, "Default__SkeletalMesh");
    imports.skeleton = imports.Object("Skeleton", references.skeleton);
    imports.material = imports.Object("MaterialInstanceConstant", references.material);
    return imports;
}

// The .uasset. `serialSize` is the export's size in the .uexp, `guid` the package's.
void WriteHeader(Bytes& out, const cooked::NameTable& names, const Imports& imports, const References& references,
                 const std::string& packagePath, size_t serialSize, const uint8_t guid[16]) {
    std::string upper = packagePath;
    for (char& c : upper) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    const int32_t nameCount = static_cast<int32_t>(names.Ordered().size());

    out.U32(cooked::kPackageTag);
    out.I32(-7);   // legacy version
    out.I32(0);    // legacy UE3 version
    out.I32(0);    // file version: cooked "unversioned"
    out.I32(0);    // licensee version
    out.I32(0);    // custom versions
    const size_t headerSizeAt = out.Size();
    out.I32(0);
    out.String("None");       // folder name
    out.U32(0x80000000u);     // filtered of editor data
    out.I32(nameCount);
    const size_t nameOffsetAt = out.Size();
    out.I32(0);
    out.I32(0);   // gatherable text count
    out.I32(0);   // and its offset
    out.I32(1);   // exports
    const size_t exportOffsetAt = out.Size();
    out.I32(0);
    out.I32(static_cast<int32_t>(imports.rows.size()));
    const size_t importOffsetAt = out.Size();
    out.I32(0);
    const size_t dependsOffsetAt = out.Size();
    out.I32(0);
    out.I32(0);   // soft references and their offset
    out.I32(0);
    out.I32(0);   // searchable names offset
    out.I32(0);   // thumbnail table offset
    out.Raw(guid, 16);
    out.I32(1);   // one generation: exports, names
    out.I32(1);
    out.I32(nameCount);
    for (int engine = 0; engine < 2; ++engine) {   // saved by and compatible with: all zero when unversioned
        out.U16(0);
        out.U16(0);
        out.U16(0);
        out.U32(0);
        out.I32(0);
    }
    out.U32(0);   // compression flags
    out.I32(0);   // compressed chunks
    out.U32(static_cast<uint32_t>(
        mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(upper.data()), upper.size())));
    out.I32(0);   // additional packages to cook
    const size_t registryOffsetAt = out.Size();
    out.I32(0);
    const size_t bulkStartAt = out.Size();
    out.I64(0);
    out.I32(0);   // world tile info offset
    out.I32(0);   // chunk ids
    out.I32(4);   // preload dependencies: skeleton, material, class, template
    const size_t preloadOffsetAt = out.Size();
    out.I32(0);

    out.Patch32(nameOffsetAt, static_cast<int32_t>(out.Size()));
    for (const auto& name : names.Ordered()) {
        out.String(name);
        out.U32(cooked::NameHash(name));
    }
    out.Patch32(importOffsetAt, static_cast<int32_t>(out.Size()));
    for (const Import& row : imports.rows) {
        out.Name(row.classPackage);
        out.Name(row.className);
        out.I32(row.outer);
        out.Name(row.objectName);
    }
    out.Patch32(exportOffsetAt, static_cast<int32_t>(out.Size()));
    out.I32(imports.classIndex);
    out.I32(0);   // super
    out.I32(imports.templateIndex);
    out.I32(0);   // outer
    out.Name(references.objectName);
    out.U32(0x1 | 0x2);   // public, standalone
    out.I64(static_cast<int64_t>(serialSize));
    const size_t serialOffsetAt = out.Size();
    out.I64(0);
    out.Flag(false);   // forced export
    out.Flag(false);   // not for clients
    out.Flag(false);   // not for servers
    out.Zeros(16);     // package guid
    out.U32(0);        // package flags
    out.Flag(true);    // not always loaded for the editor's game
    out.Flag(true);    // is the asset
    out.I32(0);        // first dependency
    out.I32(1);        // serialize before serialize: the skeleton
    out.I32(1);        // create before serialize: the material
    out.I32(2);        // serialize before create: the class and the template
    out.I32(0);        // create before create
    out.Patch32(dependsOffsetAt, static_cast<int32_t>(out.Size()));
    out.I32(0);   // the export depends on nothing more
    out.Patch32(registryOffsetAt, static_cast<int32_t>(out.Size()));
    out.I32(0);   // asset registry entries
    out.Patch32(preloadOffsetAt, static_cast<int32_t>(out.Size()));
    out.I32(imports.skeleton);
    out.I32(imports.material);
    out.I32(imports.classIndex);
    out.I32(imports.templateIndex);

    const int32_t total = static_cast<int32_t>(out.Size());
    out.Patch32(headerSizeAt, total);
    out.Patch64(serialOffsetAt, total);
    out.Patch64(bulkStartAt, static_cast<int64_t>(total) + static_cast<int64_t>(serialSize));
}

}  // namespace

const char* Build(const MeshData& mesh, const SkeletonData& skeleton, const References& references,
                  const std::string& packagePath, Sha256Fn sha256, Package& out) {
    out = {};
    std::vector<std::array<int, 2>> boneOf;
    if (const char* wrong = CheckInput(mesh, skeleton, boneOf)) return wrong;
    for (const std::string_view text : {std::string_view(references.skeleton), std::string_view(references.material),
                                        std::string_view(references.objectName),
                                        std::string_view(references.slotName), std::string_view(packagePath)}) {
        if (!Ascii(text)) return "a reference or the package's path is not plain text";
    }

    const Imports imports = MakeImports(references);
    const cooked::ExportModel model = cooked::MakeExportModel(mesh, boneOf);
    const cooked::ExportImports used{imports.skeleton, imports.material};

    // The first pass over the export and the header's strings collects every name; the table is then ordered.
    cooked::NameTable names;
    {
        Bytes scratch(names);
        cooked::WriteExport(scratch, mesh, skeleton, model, used, references.slotName);
        for (const Import& row : imports.rows) {
            scratch.Name(row.classPackage);
            scratch.Name(row.className);
            scratch.Name(row.objectName);
        }
        scratch.Name(references.objectName);
    }
    names.Add(packagePath);   // the cooker lists the package's own path
    names.Freeze();

    Bytes body(names);
    const size_t serialSize = cooked::WriteExport(body, mesh, skeleton, model, used, references.slotName);

    std::vector<uint8_t> hashed(packagePath.begin(), packagePath.end());
    hashed.insert(hashed.end(), body.b.begin(), body.b.end());
    uint8_t digest[32];
    if (!sha256(hashed.data(), hashed.size(), digest)) return "the package's guid could not be hashed";

    Bytes head(names);
    WriteHeader(head, names, imports, references, packagePath, serialSize, digest);
    out.uasset = std::move(head.b);
    out.uexp = std::move(body.b);
    return nullptr;
}

}  // namespace ue_wrap::skeletal_mesh_package
