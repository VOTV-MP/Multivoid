// coop/dev/model_import_probe_cases.cpp -- the model import probe's cases, in the order they run. Each writes its own
// models under its own folder, then spawns and loads a printed object as coop/props/printed_object_client does and reads
// the object on a later tick. A failed load is an answer, so a case is unmeasured only when it could not be asked. The
// load of a face index out of range runs last of all.

#include "model_import_fixtures.h"
#include "model_import_probe_detail.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_procmesh.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>

namespace coop::dev::model_import_probe::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace PM = ue_wrap::printed_model;
namespace PX = ue_wrap::engine::procmesh;
namespace FX = fixtures;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr int kStillTicks = 30;                    // the mesh unmoved this many ticks in a row is at rest
constexpr float kStillCm = 0.05f;
constexpr float kBesideCm = 12.f;

std::string Text(const std::wstring& s) { return ue_wrap::log::Text(s); }

}  // namespace

std::wstring CaseDir(const std::wstring& name) { return FX::Root() + L"\\" + name; }
std::wstring ModelDir(const std::wstring& root, const std::wstring& model) { return root + L"\\meshes\\printer\\" + model; }
std::wstring ObjPath(const std::wstring& root, const std::wstring& model) {
    return ModelDir(root, model) + L"\\" + model + L".obj";
}

bool Write(Run& run, const std::wstring& path, const std::string& bytes) {
    unsigned long error = 0;
    if (FX::Put(path, bytes, &error)) return true;
    Skip(run, "a fixture of %zu chars' path could not be written (Win32 %lu)", path.size(), error);
    return false;
}

namespace {

// A cube with one material, the form the texture and config cases share.
bool WriteMaterialCube(Run& run, const std::wstring& model, float half, const char* material) {
    const std::string use = std::string("usemtl ") + material + "\n";
    return Write(run, ObjPath(run.root, model), FX::CubeObj(half, "mtllib a.mtl\n", use, "")) &&
           Write(run, ModelDir(run.root, model) + L"\\a.mtl", std::string("newmtl ") + material + "\nKd 0.8 0.8 0.8\n");
}

}  // namespace

bool SpawnAndLoad(Run& run, ue_wrap::CachedObjRef& ref, const std::wstring& model, float up, bool configInfo) {
    void* const a = PM::Spawn(model, Spot(up), FRotator{0.f, 0.f, 0.f});
    if (!a) {
        Skip(run, "a printed object could not be spawned");
        return false;
    }
    ref.Set(a);
    if (!LoadUnderScope(run, a, configInfo)) {
        Skip(run, "the asset folder scope is not live: nothing was loaded");
        return false;
    }
    return true;
}

// ---- one load, then a read --------------------------------------------------------------------------------------------

std::wstring ModelOf(int fx) {
    switch (fx) {
    case kScoped: return L"probecube";
    case kMtlOutside: return L"out";
    case kPath200: case kPath250: case kPath300: return L"lp";
    case kSpace: return L"my model";
    case kCyrillic: return L"\u043c\u043e\u0434\u0435\u043b\u044c";
    case kGrid1k: case kGrid20k: case kGrid100k: case kGrid300k: return L"grid";
    case kPng: return L"gridtex";
    case kRubbish: case kEmpty: case kNan: case kNoFaces: case kIndex: return L"bad";
    default: return L"sec";
    }
}

namespace {

int PathTarget(int fx) { return fx == kPath200 ? 200 : fx == kPath250 ? 250 : fx == kPath300 ? 300 : 0; }

// The folder whose .obj path is `target` characters long; false when the data folder alone makes it longer.
bool PaddedRoot(Run& run, int target, const std::wstring& model) {
    std::wstring root = CaseDir(L"p" + std::to_wstring(target));
    const size_t shortest = ObjPath(root, model).size();
    if (shortest > static_cast<size_t>(target)) {
        Skip(run, "the data folder alone makes the path %zu characters, past %d", shortest, target);
        return false;
    }
    size_t pad = static_cast<size_t>(target) - shortest;
    while (pad >= 2) {
        size_t k = pad - 1 < 60 ? pad - 1 : 60;
        if (pad - 1 - k == 1) --k;
        root += L"\\" + std::wstring(k, L'p');
        pad -= k + 1;
    }
    if (pad == 1) root += L"p";
    run.root = root;
    return true;
}

std::string FailObj(int fx) {
    const std::string corners =
        "v -10 -10 0\nv 10 -10 0\nv 10 10 0\nv -10 10 0\nv -10 -10 20\nv 10 -10 20\nv 10 10 20\nv -10 10 20\n";
    if (fx == kRubbish) return "this is not a model\n\x01\x02\x7f {]( v f f f\nv one two three\nf a b c\n";
    if (fx == kEmpty) return {};
    if (fx == kNoFaces) return corners;
    if (fx == kIndex) return corners + "f 1 2 999999\n";
    std::string cube = FX::CubeObj(10.f, "", "", "");
    const size_t end = cube.find('\n');
    return "v nan nan nan" + cube.substr(end);
}

}  // namespace

bool WriteOne(Run& run, int fx) {
    const std::wstring model = ModelOf(fx);
    run.root = CaseDir(L"one" + std::to_wstring(fx));
    if (PathTarget(fx) && !PaddedRoot(run, PathTarget(fx), model)) return false;
    const std::wstring dir = ModelDir(run.root, model);
    std::string head, first, second, obj;
    switch (fx) {
    case kO: first = "o partA\n"; second = "o partB\n"; break;
    case kG: first = "g partA\n"; second = "g partB\n"; break;
    case kMtlFile:
    case kMtlMissing: head = "mtllib a.mtl\n"; first = "usemtl mA\n"; second = "usemtl mB\n"; break;
    case kUseMtl: first = "usemtl mA\n"; second = "usemtl mB\n"; break;
    case kMtlOutside: head = "mtllib ..\\..\\other\\b.mtl\n"; first = "usemtl out\n"; break;
    default: break;
    }
    if (fx == kMtlFile && !Write(run, dir + L"\\a.mtl", "newmtl mA\nKd 1 0 0\nnewmtl mB\nKd 0 1 0\n")) return false;
    if (fx == kMtlOutside && !Write(run, run.root + L"\\meshes\\other\\b.mtl", "newmtl out\nKd 0.2 0.4 0.8\n")) return false;
    if (fx >= kRubbish) {
        obj = FailObj(fx);
    } else if (fx >= kGrid1k) {
        const int n = fx == kGrid20k ? 100 : fx == kGrid100k ? 224 : fx == kGrid300k ? 388 : 23;
        obj = FX::GridObj(n, "mtllib a.mtl\nusemtl g1\n");
        if (!Write(run, dir + L"\\a.mtl", "newmtl g1\nKd 0.8 0.8 0.8\n")) return false;
        if (fx == kPng) {
            const std::string png = FX::Png(2048, 1);
            if (png.empty()) {
                Skip(run, "the PNG could not be encoded");
                return false;
            }
            if (!Write(run, dir + L"\\diffuse_g1.png", png) || !Write(run, dir + L"\\diffuse_" + model + L".png", png))
                return false;
            Note("diffuse PNG 2048 x 2048, %zu bytes", png.size());
        }
    } else {
        obj = FX::CubeObj(10.f, head, first, second);
    }
    if (!Write(run, ObjPath(run.root, model), obj)) return false;
    Note("model '%s', obj %zu bytes, obj path %zu characters", Text(model).c_str(), obj.size(),
         ObjPath(run.root, model).size());
    return true;
}

namespace {

void LogImport(const std::wstring& path) {
    PM::Imported got;
    if (!PM::Import(path, got)) {
        Note("importer: its answer could not be read");
        return;
    }
    Note("importer: success=%d sections=%zu message '%s'", got.success ? 1 : 0, got.sections.size(), Text(got.message).c_str());
    for (const PM::Section& s : got.sections)
        Note("importer section: model '%s' geometry '%s' material '%s' texture '%s' diffuse rgba %d %d %d %d, %d vertices "
             "%d triangles", Text(s.model).c_str(), Text(s.geometry).c_str(), Text(s.material).c_str(),
             Text(s.texture).c_str(), s.diffuse[0], s.diffuse[1], s.diffuse[2], s.diffuse[3], s.vertices, s.triangles);
}

// The game's own folder as GetAssetFolder answers it once the scope is gone.
void LogOutside() {
    std::wstring folder;
    if (!ue_wrap::asset_folder_scope::Ask(ue_wrap::world_singleton::Gamemode(), folder)) {
        Note("outside the scope: GetAssetFolder did not run");
        return;
    }
    Note("outside the scope: GetAssetFolder answers '%s' (%s the rig's folder)", Text(folder).c_str(),
         folder == RigFolder() ? "is" : "is NOT");
}

Status OneLoad(Run& run, int fx) {
    switch (run.phase) {
    case 0:
        if (!WriteOne(run, fx)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 1:  // a frame with no write and no load, to set beside the load's
        run.stamp = Stamp();
        Next(run);
        return Status::Running;
    case 2:
        Note("a frame without the load: %.2f ms", MsSince(run.stamp));
        run.stamp = Stamp();
        if (!SpawnAndLoad(run, run.actor, ModelOf(fx), kAirCm, false)) return Status::Unmeasured;
        if (fx == kScoped) LogOutside();
        Next(run);
        return Status::Running;
    default: {
        float delta = 0.f;
        E::TryGetWorldDeltaSeconds(delta);
        Note("the load's frame: %.2f ms (world delta %.2f ms)", MsSince(run.stamp), delta * 1000.f);
        LogState("after load", run.actor.Get());
        if (fx >= kPlain && fx <= kMtlOutside) LogImport(ObjPath(run.root, ModelOf(fx)));
        return Status::Measured;
    }
    }
}

// ---- the importer's caches --------------------------------------------------------------------------------------------

bool WriteCachePng(Run& run, int side, uint32_t seed) {
    const std::string png = FX::Png(side, seed);
    const std::wstring dir = ModelDir(run.root, L"tex");
    if (png.empty()) {
        Skip(run, "the PNG could not be encoded");
        return false;
    }
    return Write(run, dir + L"\\diffuse_g1.png", png) && Write(run, dir + L"\\diffuse_tex.png", png);
}

int Width(void* actor) {
    PM::State s;
    return PM::Read(actor, s) && !s.diffuseSizes.empty() ? s.diffuseSizes[0] : -1;
}

Status CachePng(Run& run, int) {
    switch (run.phase) {
    case 0:
        run.root = CaseDir(L"cachepng");
        if (!WriteMaterialCube(run, L"tex", 10.f, "g1") || !WriteCachePng(run, 64, 1)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 1:
        if (!SpawnAndLoad(run, run.actor, L"tex", kAirCm, false)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 2:
        LogState("first object", run.actor.Get());
        if (Width(run.actor.Get()) != 64) return Skip(run, "the first load did not take the 64 px picture");
        if (!WriteCachePng(run, 128, 2)) return Status::Unmeasured;
        Note("the PNG under the same path is now 128 px");
        Next(run);
        return Status::Running;
    case 3:
        if (!SpawnAndLoad(run, run.second, L"tex", kAirCm * 2, false)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    default:
        LogState("second object", run.second.Get());
        Note("diffuse width: second object %d px, first object now %d px (64 = the old picture, 128 = the file's)",
             Width(run.second.Get()), Width(run.actor.Get()));
        return Status::Measured;
    }
}

float HalfX(void* actor) {
    FVector centre{}, half{};
    void* const mesh = PM::Mesh(actor);
    return mesh && PX::LocalBounds(mesh, centre, half) ? half.X : -1.f;
}

Status CacheObj(Run& run, int) {
    switch (run.phase) {
    case 0:
        run.root = CaseDir(L"cacheobj");
        if (!WriteMaterialCube(run, L"geo", 10.f, "g1")) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 1:
        if (!SpawnAndLoad(run, run.actor, L"geo", kAirCm, false)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 2:
        LogState("first object", run.actor.Get());
        if (HalfX(run.actor.Get()) <= 0.f) return Skip(run, "the first load built no bounds");
        Note("first object: half width %.1f", HalfX(run.actor.Get()));
        if (!WriteMaterialCube(run, L"geo", 25.f, "g1")) return Status::Unmeasured;
        Note("the obj under the same path is now a cube of half 25");
        Next(run);
        return Status::Running;
    case 3:
        if (!SpawnAndLoad(run, run.second, L"geo", kAirCm * 2, false)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    default:
        LogState("second object", run.second.Get());
        Note("half width: second object %.1f, first object now %.1f (10 = the old file, 25 = the new)",
             HalfX(run.second.Get()), HalfX(run.actor.Get()));
        return Status::Measured;
    }
}

// ---- properties.cfg, load(false) against load(true) -------------------------------------------------------------------

std::string Cfg(int physmat, int intensity, int filter, const std::string& name) {
    const std::string f = std::to_string(filter);
    return "filter_diffuse_sec1=" + f + "\nfilter_diffuse_" + name + "=" + f + "\nphysical_material=" +
           std::to_string(physmat) + "\nemissive_strength=0\nis_lamp=1\nlamp_color=(R=1,G=0,B=0)\nlamp_offset=(X=0,Y=0,Z=0)\n"
           "lamp_intensity=" + std::to_string(intensity) +
           "\nlamp_attenuation=2500\nlamp_shadows=0\nhealth=0\nimpact_resistance=0\ndamage_resistance=0\nlight_toggle=1\n";
}

}  // namespace

bool WriteLampModel(Run& run) {
    const std::wstring dir = ModelDir(run.root, L"lamp");
    const std::string png = FX::Png(16, 3);
    if (png.empty()) {
        Skip(run, "the PNG could not be encoded");
        return false;
    }
    return WriteMaterialCube(run, L"lamp", 10.f, "sec1") && Write(run, dir + L"\\diffuse_sec1.png", png) &&
           Write(run, dir + L"\\diffuse_lamp.png", png) && Write(run, dir + L"\\properties.cfg", Cfg(8, 5000, 1, "lamp"));
}

namespace {

Status Config(Run& run, int) {
    switch (run.phase) {
    case 0: {
        run.root = CaseDir(L"cfg");
        if (!WriteLampModel(run) ||
            !Write(run, ModelDir(run.root, L"other") + L"\\properties.cfg", Cfg(0, 777, 0, "lamp")))
            return Status::Unmeasured;
        if (!PM::ScreenModel(run.screenWas) || !PM::SetScreenModel(L"other"))
            return Skip(run, "the printer screen's model name could not be set");
        run.screenSet = true;
        Note("the model's cfg: physmat 8 (food), lamp intensity 5000, filter 1; the screen's model 'other' has: physmat 0, "
             "intensity 777, filter 0 (was '%s')", Text(run.screenWas).c_str());
        Next(run);
        return Status::Running;
    }
    case 1:
        if (!SpawnAndLoad(run, run.actor, L"lamp", kAirCm, false)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    case 2:
        LogState("load(false)", run.actor.Get());
        if (!SpawnAndLoad(run, run.second, L"lamp", kAirCm * 2, true)) return Status::Unmeasured;
        Next(run);
        return Status::Running;
    default:
        LogState("load(true)", run.second.Get());
        return Status::Measured;
    }
}

// ---- a box at rest, then the model -------------------------------------------------------------------------------------

constexpr int kRespawn = 1, kHeld = 2;

// A downward line beside the object's origin (`beside` cm along its yaw): whether it meets the object's own mesh, and
// how high above the origin.
void Trace(const char* label, void* actor, float beside) {
    void* const mesh = PM::Mesh(actor);
    void* const me = Player();
    FVector at{};
    FRotator turn{};
    if (!mesh || !me || !E::TryGetActorLocation(actor, at) || !E::TryGetActorRotation(actor, turn)) {
        Note("%s: no trace (no object)", label);
        return;
    }
    const float yaw = turn.Yaw * 3.14159265f / 180.f;
    const FVector over{at.X + beside * std::cos(yaw), at.Y + beside * std::sin(yaw), at.Z};
    const uint8_t types[3] = {0, 1, 3};  // WorldStatic, WorldDynamic, PhysicsBody
    void* const ignore[1] = {me};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::LineHitForObjects(me, {over.X, over.Y, at.Z + 150.f}, {over.X, over.Y, at.Z - 50.f}, types, 3, ignore,
                                           1, &hit)) {
        Note("%s: the trace could not run", label);
        return;
    }
    const bool own = hit.blocked && hit.component == mesh;
    Note("%s: trace %.0f cm beside the origin %s at %.1f cm above it", label, beside,
         own ? "meets the object's mesh" : (hit.blocked ? "meets something else" : "meets nothing"),
         hit.blocked ? hit.point.Z - at.Z : 0.f);
}

void Shape(const char* label, void* actor) {
    void* const mesh = PM::Mesh(actor);
    FVector centre{}, half{};
    PM::State s;
    if (mesh && PX::LocalBounds(mesh, centre, half) && PM::Read(actor, s))
        Note("%s: sections %d, collision hulls %d, bounds centre (%.1f %.1f %.1f) half (%.1f %.1f %.1f), simulating %d", label,
             s.sections, s.hulls, centre.X, centre.Y, centre.Z, half.X, half.Y, half.Z,
             E::IsComponentSimulatingPhysics(mesh) ? 1 : 0);
    else
        Note("%s: the object's shape could not be read", label);
    Trace(label, actor, 0.f);
    Trace(label, actor, kBesideCm);
}

// True once the mesh has not moved for kStillTicks ticks.
bool AtRest(Run& run, void* actor) {
    void* const mesh = PM::Mesh(actor);
    if (!mesh) return false;
    const FVector at = E::GetComponentLocation(mesh);
    const float dx = at.X - run.last.X, dy = at.Y - run.last.Y, dz = at.Z - run.last.Z;
    run.last = at;
    run.still = run.ticks > 1 && dx * dx + dy * dy + dz * dz <= kStillCm * kStillCm ? run.still + 1 : 0;
    return run.still >= kStillTicks;
}

void Delta(const char* label, void* actor, const FVector& from) {
    FVector at{};
    if (!actor || !E::TryGetActorLocation(actor, at)) {
        Note("%s: the object's position could not be read", label);
        return;
    }
    const float dx = at.X - from.X, dy = at.Y - from.Y, dz = at.Z - from.Z;
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    Note("%s: moved %.2f cm (x %.2f y %.2f z %.2f): %s", label, d, dx, dy, dz, d <= 1.f ? "kept to 1 cm" : "NOT kept to 1 cm");
}

void SayHold(const char* label, void* actor) {
    void* const me = Player();
    void* const phc = me ? E::ReadMainPlayerGrabHandle(me) : nullptr;
    void* const grabbed = phc ? E::ReadPhysicsHandleGrabbedComponent(phc) : nullptr;
    Note("%s: the player's handle holds %s", label,
         !grabbed ? "nothing" : (grabbed == PM::Mesh(actor) ? "this object's mesh" : "something else"));
}

Status Rebuild(Run& run, int how) {
    void* const me = Player();
    if (!me) return Skip(run, "no local player");
    void* actor = run.actor.Get();
    if (run.phase > 0 && run.phase < 3 && !actor) return Skip(run, "the box's object is gone");
    switch (run.phase) {
    case 0: {
        run.root = CaseDir(L"rebuild" + std::to_wstring(how));
        if (!WriteMaterialCube(run, L"rb", 10.f, "sec1")) return Status::Unmeasured;
        actor = PM::Spawn(L"rb", Spot(60.f), FRotator{0.f, 0.f, 0.f});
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
        if (!AtRest(run, actor)) return Overdue(run) ? Skip(run, "the box never came to rest") : Status::Running;
        if (!E::TryGetActorLocation(actor, run.rest) || !E::TryGetActorRotation(actor, run.restTurn))
            return Skip(run, "the box's rest could not be read");
        Shape("box at rest", actor);
        Next(run);
        return Status::Running;
    case 2: {
        if (!(how & kHeld)) {
            Next(run);
            return Status::Running;
        }
        void* const phc = E::ReadMainPlayerGrabHandle(me);
        void* const mesh = PM::Mesh(actor);
        const FVector at = E::GetComponentLocation(mesh);
        if (!run.holding) {
            if (!phc || !E::GrabWithPhysicsHandle(phc, mesh, at, run.restTurn)) return Skip(run, "the handle did not grab");
            run.holding = true;
        }
        E::SetPhysicsHandleTarget(phc, run.rest, run.restTurn);
        if (run.ticks < 10) return Status::Running;
        if (E::ReadPhysicsHandleGrabbedComponent(phc) != mesh) return Skip(run, "the handle does not hold the box");
        SayHold("box held", actor);
        Next(run);
        return Status::Running;
    }
    case 3: {
        FVector at{};
        FRotator turn{};
        if (!actor || !E::TryGetActorLocation(actor, at) || !E::TryGetActorRotation(actor, turn))
            return Skip(run, "the box's place could not be read");
        run.rest = at;
        if (how & kRespawn) {
            Destroy(run.actor);
            actor = PM::Spawn(L"rb", at, turn);
            if (!actor) return Skip(run, "the second object could not be spawned");
            run.actor.Set(actor);
            Note("the box's object destroyed and another spawned at its place");
        }
        if (!LoadUnderScope(run, actor, false)) return Skip(run, "the asset folder scope is not live: nothing was loaded");
        Delta("right after the load", actor, run.rest);
        Next(run);
        return Status::Running;
    }
    case 4:
        LogState("next tick", actor);
        if (!actor) return Status::Measured;  // the load destroyed it: that is the answer
        Delta("next tick", actor, run.rest);
        Shape("next tick", actor);
        if (run.holding) {
            SayHold("next tick", actor);
            E::ReleasePhysicsHandle(E::ReadMainPlayerGrabHandle(me));
            run.holding = false;
        }
        run.still = 0;
        Next(run);
        return Status::Running;
    default:
        if (!actor) return Skip(run, "the object went while it settled");
        if (!AtRest(run, actor)) return Overdue(run) ? Skip(run, "the model never came to rest") : Status::Running;
        Delta("at rest again", actor, run.rest);
        Shape("at rest again", actor);
        return Status::Measured;
    }
}

const Case kCases[] = {
    {"scoped", &OneLoad, kScoped},
    {"sections-plain", &OneLoad, kPlain},
    {"sections-o", &OneLoad, kO},
    {"sections-g", &OneLoad, kG},
    {"sections-usemtl", &OneLoad, kUseMtl},
    {"sections-mtllib", &OneLoad, kMtlFile},
    {"sections-mtllib-missing", &OneLoad, kMtlMissing},
    {"mtllib-outside", &OneLoad, kMtlOutside},
    {"path-200", &OneLoad, kPath200},
    {"path-250", &OneLoad, kPath250},
    {"path-300", &OneLoad, kPath300},
    {"name-space", &OneLoad, kSpace},
    {"name-cyrillic", &OneLoad, kCyrillic},
    {"cost-1k", &OneLoad, kGrid1k},
    {"cost-20k", &OneLoad, kGrid20k},
    {"cost-100k", &OneLoad, kGrid100k},
    {"cost-300k", &OneLoad, kGrid300k},
    {"cost-png2048", &OneLoad, kPng},
    {"cache-png", &CachePng, 0},
    {"cache-obj", &CacheObj, 0},
    {"config", &Config, 0},
    {"rebuild-load", &Rebuild, 0},
    {"rebuild-respawn", &Rebuild, kRespawn},
    {"held-load", &Rebuild, kHeld},
    {"held-respawn", &Rebuild, kHeld | kRespawn},
    {"clear-load", &ClearLoad, 0},
    {"canon-plain", &Canon, kPlain},
    {"canon-o", &Canon, kO},
    {"canon-g", &Canon, kG},
    {"canon-usemtl", &Canon, kUseMtl},
    {"canon-mtllib", &Canon, kMtlFile},
    {"canon-mtllib-missing", &Canon, kMtlMissing},
    {"canon-config", &Canon, kCanonConfig},
    {"bound-sections", &Bound, kBoundSections},
    {"bound-hulls", &Bound, kBoundHulls},
    {"bound-objects", &Bound, kBoundObjects},
    {"alternate-usemtl", &Bound, kAlternateUsemtl},
    {"fail-rubbish", &OneLoad, kRubbish},
    {"fail-empty", &OneLoad, kEmpty},
    {"fail-nan", &OneLoad, kNan},
    {"fail-nofaces", &OneLoad, kNoFaces},
    {"fail-index", &OneLoad, kIndex},  // last: the likeliest to crash
};

}  // namespace

const Case* Cases(int* count) {
    *count = static_cast<int>(sizeof(kCases) / sizeof(kCases[0]));
    return kCases;
}

}  // namespace coop::dev::model_import_probe::detail
