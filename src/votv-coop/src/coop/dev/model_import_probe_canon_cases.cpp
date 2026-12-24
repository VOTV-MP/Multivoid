// coop/dev/model_import_probe_canon_cases.cpp -- the probe's cases for what a guest does with a model the host sent: the
// grey box cleared and the model loaded on the same actor, the canonical texts of coop/printer_model loaded beside the raw
// ones they came from, and a model at the readers' bounds.

#include "model_import_fixtures.h"
#include "model_import_probe_detail.h"

#include "coop/printer_model/model_cfg.h"
#include "coop/printer_model/model_png.h"
#include "coop/printer_model/model_text.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_procmesh.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

namespace coop::dev::model_import_probe::detail {
namespace {

namespace E    = ue_wrap::engine;
namespace PM   = ue_wrap::printed_model;
namespace PX   = ue_wrap::engine::procmesh;
namespace FX   = fixtures;
namespace VPM  = coop::printer_model;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// ---- the grey box cleared, then the load ------------------------------------------------------------------------------

void Counts(const char* label, void* actor) {
    PM::State s;
    if (PM::Read(actor, s))
        Note("%s: sections %d, collision hulls %d", label, s.sections, s.hulls);
    else
        Note("%s: the object could not be read", label);
}

// ---- the readers over a case's files ----------------------------------------------------------------------------------

bool ReadWhole(const std::wstring& path, std::string& out) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool Refused(Run& run, const char* part, VPM::Refusal why) {
    Skip(run, "the readers refused the %s: %s", part, VPM::RefusalName(why));
    return false;
}

// The model at `from` read and written again under `to`, as a guest's folder holds it: the obj, the mtl as m.mtl when the
// obj's mtllib names a file of the folder, the cfg and the named pictures.
bool WriteCanonical(Run& run, const std::wstring& from, const std::wstring& to, const std::wstring& model,
                    const std::vector<std::wstring>& pictures) {
    const std::wstring in = ModelDir(from, model), out = ModelDir(to, model);
    std::string raw, mtl, cfg, text;
    if (!ReadWhole(ObjPath(from, model), raw)) {
        Skip(run, "the raw obj could not be read back");
        return false;
    }
    const std::string_view named = VPM::FirstMtllib(raw);
    // A plain file name of the folder: the probe's own fixtures name a file beside the obj or one that is absent.
    const bool hasMtl = !named.empty() && named.find_first_of("\\/") == std::string_view::npos &&
                        ReadWhole(in + L"\\" + std::wstring(named.begin(), named.end()), mtl);
    VPM::ObjText obj;
    VPM::Refusal why = VPM::ReadObj(raw, hasMtl, obj);
    if (why != VPM::Refusal::None) return Refused(run, "obj", why);
    if (!Write(run, ObjPath(to, model), obj.text)) return false;
    Note("canonical obj %zu bytes (raw %zu)", obj.text.size(), raw.size());
    if (hasMtl) {
        why = VPM::ReadMtl(mtl, text);
        if (why != VPM::Refusal::None) return Refused(run, "mtl", why);
        if (!Write(run, out + L"\\m.mtl", text)) return false;
    }
    if (ReadWhole(in + L"\\properties.cfg", cfg)) {
        why = VPM::ReadCfg(cfg, text);
        if (why != VPM::Refusal::None) return Refused(run, "cfg", why);
        if (!Write(run, out + L"\\properties.cfg", text)) return false;
    }
    for (const std::wstring& name : pictures) {
        std::string bytes;
        VPM::Picture picture;
        std::vector<uint8_t> png;
        if (!ReadWhole(in + L"\\" + name, bytes)) {
            Skip(run, "a raw picture could not be read back");
            return false;
        }
        why = VPM::DecodePicture(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), picture);
        if (why != VPM::Refusal::None) return Refused(run, "picture", why);
        if (!VPM::EncodePicture(picture, png)) {
            Skip(run, "a picture could not be written again");
            return false;
        }
        if (!Write(run, out + L"\\" + name, std::string(png.begin(), png.end()))) return false;
    }
    return true;
}

std::wstring CanonRoot(int fx) { return CaseDir(L"canon" + (fx == kCanonConfig ? std::wstring(L"cfg") : std::to_wstring(fx))); }

struct Shape {
    PM::State state;
    FVector centre{}, half{};
};

bool ReadShape(void* actor, Shape& out) {
    void* const mesh = PM::Mesh(actor);
    return mesh && PM::Read(actor, out.state) && PX::LocalBounds(mesh, out.centre, out.half);
}

bool Near(const FVector& a, const FVector& b) {
    return std::fabs(a.X - b.X) <= 0.01f && std::fabs(a.Y - b.Y) <= 0.01f && std::fabs(a.Z - b.Z) <= 0.01f;
}

// False when an object could not be read, so nothing was compared.
bool Compare(void* raw, void* canonical, bool config) {
    Shape a, b;
    if (!ReadShape(raw, a) || !ReadShape(canonical, b)) return false;
    Note("canon: bounds raw centre (%.2f %.2f %.2f) half (%.2f %.2f %.2f), canonical centre (%.2f %.2f %.2f) half "
         "(%.2f %.2f %.2f)", a.centre.X, a.centre.Y, a.centre.Z, a.half.X, a.half.Y, a.half.Z, b.centre.X, b.centre.Y,
         b.centre.Z, b.half.X, b.half.Y, b.half.Z);
    std::string differs;
    const auto differ = [&differs](bool same, const char* what) {
        if (!same) differs += std::string(differs.empty() ? "" : ", ") + what;
    };
    differ(a.state.loaded == b.state.loaded, "loaded");
    differ(a.state.sectionNames == b.state.sectionNames, "section names");
    differ(a.state.sections == b.state.sections, "section count");
    differ(a.state.hulls == b.state.hulls, "hulls");
    differ(Near(a.centre, b.centre) && Near(a.half, b.half), "bounds");
    if (config) {
        differ(a.state.diffuseSizes == b.state.diffuseSizes, "texture sizes");
        differ(a.state.diffuseFilters == b.state.diffuseFilters, "texture filters");
        differ(a.state.isLamp == b.state.isLamp && a.state.lampIntensity == b.state.lampIntensity &&
                   a.state.lightToggleData == b.state.lightToggleData,
               "lamp");
        differ(a.state.physicalMaterial == b.state.physicalMaterial && a.state.edible == b.state.edible, "physical material");
    }
    if (differs.empty()) {
        Note("canon: SAME, %d sections, %d hulls", b.state.sections, b.state.hulls);
    } else {
        Note("canon: DIFFERS in %s", differs.c_str());
        Differs();
    }
    return true;
}

// ---- models at the bounds ---------------------------------------------------------------------------------------------

void Vertex(std::string& obj, float x, float y, float z) {
    char line[96];
    std::snprintf(line, sizeof(line), "v %.4f %.4f %.4f\n", x, y, z);
    obj += line;
}

void Triangle(std::string& obj, int a, int b, int c) {
    char line[64];
    std::snprintf(line, sizeof(line), "f %d %d %d\n", a, b, c);
    obj += line;
}

// The i-th small closed box of a row: its vertices, `lines`, its faces.
void Box(std::string& obj, int i, const std::string& lines) {
    static const int kFaces[12][3] = {{1, 4, 3}, {1, 3, 2}, {5, 6, 7}, {5, 7, 8}, {1, 2, 6}, {1, 6, 5},
                                      {2, 3, 7}, {2, 7, 6}, {3, 4, 8}, {3, 8, 7}, {4, 1, 5}, {4, 5, 8}};
    const float x = static_cast<float>(i) * 12.f - 186.f;
    for (int k = 0; k < 8; ++k)
        Vertex(obj, x + (k == 1 || k == 2 || k == 5 || k == 6 ? 5.f : -5.f), k == 2 || k == 3 || k == 6 || k == 7 ? 5.f : -5.f,
               k < 4 ? 0.f : 10.f);
    obj += lines;
    for (const auto& f : kFaces) Triangle(obj, i * 8 + f[0], i * 8 + f[1], i * 8 + f[2]);
}

// 32 boxes in a row, each a section of its own material.
void SectionsModel(std::string& obj, std::string& mtl) {
    obj = "mtllib a.mtl\n";
    for (int i = 0; i < 32; ++i) {
        const std::string name = "s" + std::to_string(i);
        Box(obj, i, "usemtl " + name + "\n");
        mtl += "newmtl " + name + "\nKd 0.8 0.8 0.8\n";
    }
}

// 32 boxes in a row, each an o part, all of one material.
void ObjectsModel(std::string& obj, std::string& mtl) {
    obj = "mtllib a.mtl\n";
    for (int i = 0; i < 32; ++i) Box(obj, i, "o p" + std::to_string(i) + "\nusemtl m\n");
    mtl = "newmtl m\nKd 0.8 0.8 0.8\n";
}

// 64 boxes in a row, each a usemtl run of its own, the two materials in turn.
void AlternateModel(std::string& obj, std::string& mtl) {
    obj = "mtllib a.mtl\n";
    for (int i = 0; i < 64; ++i) Box(obj, i, i % 2 ? "usemtl b\n" : "usemtl a\n");
    mtl = "newmtl a\nKd 0.8 0.8 0.8\nnewmtl b\nKd 0.2 0.2 0.2\n";
}

// The probe's cube as the visible part, and 16 UCX_ rings of 256 vertices and 512 triangles each around it.
void HullsModel(std::string& obj, std::string& mtl) {
    obj = FX::CubeObj(10.f, "mtllib a.mtl\no body\nusemtl g1\n", "", "");
    mtl = "newmtl g1\nKd 0.8 0.8 0.8\n";
    constexpr float kTurn = 2.f * 3.14159265f / 16.f;
    int first = 9;  // behind the cube's 8 vertices
    for (int h = 0; h < 16; ++h) {
        obj += "o UCX_" + std::to_string(h) + "\n";
        const float cx = static_cast<float>(h % 4) * 70.f - 105.f, cy = static_cast<float>(h / 4) * 70.f - 105.f;
        for (int i = 0; i < 16; ++i)
            for (int j = 0; j < 16; ++j) {
                const float ring = 20.f + 8.f * std::cos(j * kTurn);
                Vertex(obj, cx + ring * std::cos(i * kTurn), cy + ring * std::sin(i * kTurn), 8.f + 8.f * std::sin(j * kTurn));
            }
        for (int i = 0; i < 16; ++i)
            for (int j = 0; j < 16; ++j) {
                const int a = first + i * 16 + j, b = first + ((i + 1) % 16) * 16 + j;
                const int c = first + ((i + 1) % 16) * 16 + (j + 1) % 16, d = first + i * 16 + (j + 1) % 16;
                Triangle(obj, a, b, c);
                Triangle(obj, a, c, d);
            }
        first += 256;
    }
}

bool WriteBound(Run& run, int which, const std::wstring& model) {
    std::string raw, rawMtl, mtl;
    if (which == kBoundSections) SectionsModel(raw, rawMtl);
    else if (which == kBoundHulls) HullsModel(raw, rawMtl);
    else if (which == kBoundObjects) ObjectsModel(raw, rawMtl);
    else AlternateModel(raw, rawMtl);
    VPM::ObjText obj;
    VPM::Refusal why = VPM::ReadObj(raw, true, obj);
    if (why != VPM::Refusal::None) return Refused(run, "obj", why);
    why = VPM::ReadMtl(rawMtl, mtl);
    if (why != VPM::Refusal::None) return Refused(run, "mtl", why);
    Note("canonical obj %zu bytes: %u sections, %u UCX_ objects, %u triangles", obj.text.size(), obj.sections, obj.hulls,
         obj.triangles);
    return Write(run, ObjPath(run.root, model), obj.text) && Write(run, ModelDir(run.root, model) + L"\\m.mtl", mtl);
}

}  // namespace

Status ClearLoad(Run& run, int) {
    void* actor = run.actor.Get();
    if (run.phase > 0 && !actor) return Skip(run, "the box's object is gone");
    switch (run.phase) {
    case 0: {
        run.root = CaseDir(L"clearload");
        const std::wstring dir = ModelDir(run.root, L"clr");
        if (!Write(run, ObjPath(run.root, L"clr"), FX::CubeObj(10.f, "mtllib a.mtl\n", "usemtl sec1\n", "")) ||
            !Write(run, dir + L"\\a.mtl", "newmtl sec1\nKd 0.8 0.8 0.8\n"))
            return Status::Unmeasured;
        actor = PM::Spawn(L"clr", Spot(60.f), FRotator{0.f, 0.f, 0.f});
        void* const mesh = PM::Mesh(actor);
        if (!mesh) return Skip(run, "a printed object could not be spawned");
        run.actor.Set(actor);
        // The box coop/props raises for a model the player lacks: the mesh cleared, one box with its hull, physics on.
        if (!PX::Clear(mesh) || !PX::BuildBox(mesh, 0, kBoxCentre, kBoxHalf, true) || !E::SetComponentSimulatePhysics(mesh, true))
            return Skip(run, "the box could not be built");
        Next(run);
        return Status::Running;
    }
    case 1:
        Counts("the box", actor);
        if (!PX::Clear(PM::Mesh(actor))) return Skip(run, "the box could not be cleared");
        Counts("cleared", actor);
        if (!LoadUnderScope(run, actor, true)) return Skip(run, "the asset folder scope is not live: nothing was loaded");
        Next(run);
        return Status::Running;
    default:
        LogState("clear + load, next tick", actor);
        Counts("clear + load", actor);
        return Status::Measured;
    }
}

Status Canon(Run& run, int fx) {
    const bool config = fx == kCanonConfig;
    const std::wstring model = config ? std::wstring(L"lamp") : ModelOf(fx);
    switch (run.phase) {
    case 0: {
        std::vector<std::wstring> pictures;
        if (config) {
            run.root = CaseDir(L"canonraw");
            if (!WriteLampModel(run)) return Status::Unmeasured;
            pictures = {L"diffuse_sec1.png", L"diffuse_lamp.png"};
        } else if (!WriteOne(run, fx)) {
            return Status::Unmeasured;
        }
        if (!WriteCanonical(run, run.root, CanonRoot(fx), model, pictures)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    }
    case 1:
        if (!SpawnAndLoad(run, run.actor, model, kAirCm, config)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 2:
        LogState("raw", run.actor.Get());
        run.root = CanonRoot(fx);
        if (!SpawnAndLoad(run, run.second, model, kAirCm * 2, config)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    default:
        LogState("canonical", run.second.Get());
        if (!Compare(run.actor.Get(), run.second.Get(), config)) return Skip(run, "a loaded shape could not be read: not compared");
        return Status::Measured;
    }
}

Status Bound(Run& run, int which) {
    static const wchar_t* const kModels[] = {L"bsec", L"bhull", L"bobj", L"balt"};  // by `which`
    const std::wstring model = kModels[which];
    switch (run.phase) {
    case 0:
        run.root = CaseDir(model);
        if (!WriteBound(run, which, model)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 1:
        if (!SpawnAndLoad(run, run.actor, model, kAirCm, true)) return Status::Unmeasured;  // the load's time is logged
        Next(run);
        return Status::Running;
    default:
        LogState("at the bound", run.actor.Get());
        return Status::Measured;
    }
}

}  // namespace coop::dev::model_import_probe::detail
