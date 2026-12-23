// coop/dev/model_import_probe_detail.h (the src tree, private) -- what the model import probe's files share:
// model_import_probe (the case runner, the load inside the scope, the log and the verdict) and model_import_probe_cases
// (the cases). Nothing outside coop/dev includes it.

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

// ---- model_import_probe.cpp ------------------------------------------------------------------------------------------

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
