// coop/dev/model_import_probe_detail.h (the src tree, private) -- what the model import probe's files share:
// model_import_probe (the case runner, the load inside the scope, the log and the verdict), model_import_probe_cases (the
// cases and their fixtures) and model_import_probe_canon_cases (the cases of the model readers' texts and bounds).
// Nothing outside coop/dev includes it.

#pragma once

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::model_import_probe::detail {

constexpr const char* kTag = "model_import_probe";
constexpr uint64_t kWaitBoundMs = 60000;  // a wait on the object's own state: past it the case is unmeasured

enum class Status { Running, Measured, Unmeasured };

// What one case carries from tick to tick. Its objects are destroyed and the rest reset between cases.
struct Run {
    int phase = 0;
    int ticks = 0;             // ticks spent in this phase
    uint64_t phaseMs = 0;      // when this phase began
    std::string why;           // why the case is unmeasured
    ue_wrap::CachedObjRef actor, second;
    std::wstring root;         // the folder the scope answers with
    int64_t stamp = 0;         // a QPC reading a later tick measures from
    ue_wrap::FVector rest{}, last{};
    ue_wrap::FRotator restTurn{};
    int still = 0;             // ticks in a row the mesh has not moved
    std::wstring screenWas;    // the printer screen's model name, to put back
    bool screenSet = false;
    bool holding = false;      // the player's physics handle holds the object
};

struct Case {
    const char* name;
    Status (*step)(Run&, int arg);
    int arg;
};

// ---- model_import_probe_cases.cpp ------------------------------------------------------------------------------------

const Case* Cases(int* count);

// Its fixtures, which the step-0 cases build on. The one-load cases by number:
enum One {
    kScoped, kPlain, kO, kG, kUseMtl, kMtlFile, kMtlMissing, kMtlOutside, kPath200, kPath250, kPath300, kSpace, kCyrillic,
    kGrid1k, kGrid20k, kGrid100k, kGrid300k, kPng, kRubbish, kEmpty, kNan, kNoFaces, kIndex
};

inline constexpr float kAirCm = 200.f;                // where a load-and-read object is spawned above the spot
inline const ue_wrap::FVector kBoxCentre{0.f, 0.f, 10.f};  // the box of a model of the probe's 20 cm cube, wider on x and
inline const ue_wrap::FVector kBoxHalf{14.f, 14.f, 10.f};  // y so that a trace beside the cube tells whether it is there

std::wstring CaseDir(const std::wstring& name);
std::wstring ModelDir(const std::wstring& root, const std::wstring& model);
std::wstring ObjPath(const std::wstring& root, const std::wstring& model);
std::wstring ModelOf(int fx);
// False, with the case unmeasured, when the file could not be written.
bool Write(Run& run, const std::wstring& path, const std::string& bytes);
// The one-load case's files, under run.root, which it sets.
bool WriteOne(Run& run, int fx);
// The config case's lamp model under run.root: a cube of one material, its two pictures and its properties.cfg.
bool WriteLampModel(Run& run);
// Spawns a printed object of `model` `up` cm above the spot and loads it inside the scope.
bool SpawnAndLoad(Run& run, ue_wrap::CachedObjRef& ref, const std::wstring& model, float up, bool configInfo);

// ---- model_import_probe_canon_cases.cpp ------------------------------------------------------------------------------

constexpr int kCanonConfig = -1;       // Canon's arg for the lamp model; else a One
constexpr int kBoundSections = 0, kBoundHulls = 1, kBoundObjects = 2, kAlternateUsemtl = 3;
// The grey box cleared, then the model loaded on the same actor.
Status ClearLoad(Run& run, int arg);
// A case's raw files, and the same passed through the model readers, loaded side by side and compared.
Status Canon(Run& run, int fx);
// A model at the readers' bounds, as its reader writes it, loaded and timed.
Status Bound(Run& run, int which);

// ---- model_import_probe.cpp ------------------------------------------------------------------------------------------

// The case in progress found its two loads differing: the verdict is FAIL, naming the first such case.
void Differs();
// One log line of the case in progress.
void Note(const char* fmt, ...);
// Unmeasured, with the reason.
Status Skip(Run& run, const char* fmt, ...);
void Next(Run& run);
bool Overdue(const Run& run);

int64_t Stamp();
double MsSince(int64_t stamp);

// Where the probe's objects are spawned: in front of the player, fixed at the probe's start.
ue_wrap::FVector Spot(float up);
void* Player();
const std::wstring& RigFolder();

// The object's `load(configInfo)` with run.root answering GetAssetFolder: the call's time, the questions asked and by
// whom, and the hints raised during it are logged. False when the scope was not live (nothing was called).
bool LoadUnderScope(Run& run, void* actor, bool configInfo);
// What the object holds now (ue_wrap/devices/printed_model::State), and every hint raised since the last load.
void LogState(const char* label, void* actor);
void Destroy(ue_wrap::CachedObjRef& ref);

}  // namespace coop::dev::model_import_probe::detail
