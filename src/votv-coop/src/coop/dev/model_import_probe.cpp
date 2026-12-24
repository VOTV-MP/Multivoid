// coop/dev/model_import_probe.cpp -- see coop/dev/model_import_probe.h. The cases are model_import_probe_cases.cpp; this
// file runs them one at a time, holds the load inside the asset folder's scope, the log, the hint watch and the verdict.

#include "coop/dev/model_import_probe.h"

#include "model_import_fixtures.h"
#include "model_import_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::model_import_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace AF = ue_wrap::asset_folder_scope;
namespace PM = ue_wrap::printed_model;
namespace RV = coop::rig_verdict;

constexpr uint64_t kStartBoundMs = 180000;
UE_FACT_FN(kRowAddHint, "dev.model_import_probe", L"lib_C", L"addHint", Declared);
constexpr int kHintTag = 0x4D494831;  // 'MIH1'

bool g_started = false, g_done = false;
uint64_t g_bootMs = 0;
int g_index = 0;
bool g_announced = false;
const char* g_case = "-";
Run g_run;
std::vector<std::string> g_unmeasured;
const char* g_differs = nullptr;  // the first canon case whose loads differed
std::vector<std::wstring> g_hints;  // raised since the last load
size_t g_hintsSaid = 0;
ue_wrap::FVector g_spot{};
std::wstring g_rigFolder;

std::string Text(const std::wstring& s) { return ue_wrap::log::Text(s); }

sg::Verdict OnHintPre(const sg::Call& c) {
    static R::ParamOffset sText{L"InText"};
    const int32_t off = sText.Of(c.function);
    if (off < 0) return sg::Verdict::Run;
    const uint8_t* text = sg::OutParamPtr(c, off);
    if (!text && c.locals) text = c.locals + off;
    if (text) g_hints.push_back(ue_wrap::ftext_utils::FTextToString(text));
    return sg::Verdict::Run;
}

void SayHints(const char* label) {
    for (; g_hintsSaid < g_hints.size(); ++g_hintsSaid)
        Note("%s: hint '%s'", label, Text(g_hints[g_hintsSaid]).c_str());
}

// The held object is let go, the screen's model put back and the case's objects destroyed.
void EndCase() {
    if (g_run.holding)
        if (void* const me = Player()) E::ReleasePhysicsHandle(E::ReadMainPlayerGrabHandle(me));
    if (g_run.screenSet) PM::SetScreenModel(g_run.screenWas);
    Destroy(g_run.actor);
    Destroy(g_run.second);
    g_run = Run{};
    g_announced = false;
}

void CleanUp() {
    if (!g_started) return;  // the fixtures' writers are another drill's too: an idle probe takes back nothing
    EndCase();
    sg::UnwatchName(kRowAddHint, kHintTag, &OnHintPre, nullptr);
    sg::Release("model_import_probe");
    size_t left = 0;
    const size_t gone = fixtures::RemoveAll(&left);
    if (gone || left) UE_LOGI("model_import_probe: removed %zu file(s) it wrote, %zu would not go", gone, left);
}

void Finish() {
    CleanUp();
    g_done = true;
    if (g_differs) {
        RV::Say(kTag, RV::Outcome::Fail, "%s DIFFERS from its raw files (first such case); %zu unmeasured", g_differs,
                g_unmeasured.size());
        return;
    }
    if (g_unmeasured.empty()) {
        RV::Say(kTag, RV::Outcome::Pass, "all %d cases measured", g_index);
        return;
    }
    std::string names;
    for (const std::string& n : g_unmeasured) names += (names.empty() ? "" : ", ") + n;
    RV::Say(kTag, RV::Outcome::Invalid, "%zu unmeasured: %s", g_unmeasured.size(), names.c_str());
}

// The world, the player, the printer's screen and the rig's asset folder (with the Custom Content rule) are up. Says INVALID,
// once, when they never are.
bool Start() {
    if (!g_bootMs) g_bootMs = ::GetTickCount64();
    std::string why, folder;
    std::wstring screen;
    void* const me = Player();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) why = "no local player";
    else if (!PM::ScreenModel(screen)) why = "the printer's screen (mainGamemode.printer) is not up";
    else if (!coop::dev::rig_asset_folder::Check(&folder, &why)) {}
    else if (fixtures::Root().empty()) why = "the mod has no data folder";
    else if (!PM::Class()) why = "printedObject_C did not load";
    else why.clear();
    if (!why.empty()) {
        if (::GetTickCount64() - g_bootMs > kStartBoundMs) {
            RV::Say(kTag, RV::Outcome::Invalid, "%s", why.c_str());
            g_done = true;
        }
        return false;
    }
    g_rigFolder = coop::text::FromUtf8Lossy(folder.data(), folder.size());
    const ue_wrap::FVector ahead = E::GetActorForwardVector(me);
    g_spot = {at.X + ahead.X * 300.f, at.Y + ahead.Y * 300.f, at.Z};
    sg::Acquire("model_import_probe");
    if (!sg::WatchName(kRowAddHint, kHintTag, &OnHintPre, nullptr))
        UE_LOGW("model_import_probe: the addHint watch was refused -- hints are not logged");
    g_started = true;
    int count = 0;
    Cases(&count);
    UE_LOGI("model_import_probe: %d cases, writing under '%s', rig folder '%s', spot (%.0f %.0f %.0f)", count,
            Text(fixtures::Root()).c_str(), Text(g_rigFolder).c_str(), g_spot.X, g_spot.Y, g_spot.Z);
    return true;
}

void Step() {
    int count = 0;
    const Case* const cases = Cases(&count);
    if (g_index >= count) {
        Finish();
        return;
    }
    const Case& c = cases[g_index];
    g_case = c.name;
    if (!g_announced) {
        g_announced = true;
        g_run.phaseMs = ::GetTickCount64();
        Note("running");
        ue_wrap::log::Flush();  // a crash in this case is named by this line
    }
    ++g_run.ticks;
    const Status s = c.step(g_run, c.arg);
    if (s == Status::Running) return;
    if (s == Status::Unmeasured) {
        g_unmeasured.push_back(c.name);
        Note("UNMEASURED: %s", g_run.why.c_str());
    } else {
        Note("measured");
    }
    EndCase();
    ++g_index;
}

}  // namespace

void Note(const char* fmt, ...) {
    char buf[900];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("model_import_probe: [%s] %s", g_case, buf);
}

void Differs() {
    if (!g_differs) g_differs = g_case;
}

Status Skip(Run& run, const char* fmt, ...) {
    char buf[300];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    run.why = buf;
    return Status::Unmeasured;
}

void Next(Run& run) {
    ++run.phase;
    run.ticks = 0;
    run.phaseMs = ::GetTickCount64();
}

bool Overdue(const Run& run) { return ::GetTickCount64() - run.phaseMs > kWaitBoundMs; }

int64_t Stamp() {
    LARGE_INTEGER n{};
    ::QueryPerformanceCounter(&n);
    return n.QuadPart;
}

double MsSince(int64_t stamp) {
    LARGE_INTEGER hz{};
    ::QueryPerformanceFrequency(&hz);
    return hz.QuadPart ? (Stamp() - stamp) * 1000.0 / hz.QuadPart : 0.0;
}

ue_wrap::FVector Spot(float up) { return {g_spot.X, g_spot.Y, g_spot.Z + up}; }

void* Player() {
    void* const me = coop::players::Registry::Get().Local();
    return me && R::IsLive(me) ? me : nullptr;
}

const std::wstring& RigFolder() { return g_rigFolder; }

bool LoadUnderScope(Run& run, void* actor, bool configInfo) {
    g_hints.clear();
    g_hintsSaid = 0;
    AF::Tally seen;
    bool ran = false;
    double ms = 0.0;
    {
        AF::Scope scope(run.root);
        if (!scope.Active()) return false;
        ue_wrap::log::Flush();  // a crash in the load leaves what led to it
        const int64_t t0 = Stamp();
        ran = PM::Load(actor, configInfo);
        ms = MsSince(t0);
        seen = scope.Seen();
    }
    std::string askers;
    for (int i = 0; i < seen.callerCount; ++i) {
        void* const fn = seen.callers[i].function;
        std::wstring who = L"(ProcessEvent)";
        if (fn) who = R::ToString(R::NameOf(R::OuterOf(fn))) + L"::" + R::ToString(R::NameOf(fn));
        askers += " " + Text(who) + "x" + std::to_string(seen.callers[i].calls);
    }
    Note("load(configInfo=%d) ran=%d ms=%.2f; GetAssetFolder calls=%u answered=%u from%s", configInfo ? 1 : 0, ran ? 1 : 0, ms,
         seen.calls, seen.answered, askers.empty() ? " (none)" : askers.c_str());
    SayHints("during load");
    return true;
}

void LogState(const char* label, void* actor) {
    SayHints(label);
    PM::State s;
    if (!PM::Read(actor, s)) {
        Note("%s: the object is gone or unreadable (live=%d)", label, actor && R::IsLive(actor) ? 1 : 0);
        return;
    }
    std::string names, sizes, filters, data;
    for (const std::wstring& n : s.sectionNames) names += " '" + Text(n) + "'";
    for (const int32_t v : s.diffuseSizes) sizes += " " + std::to_string(v);
    for (const int32_t v : s.diffuseFilters) filters += " " + std::to_string(v);
    for (const int32_t v : s.filtersDiffuse) data += " " + std::to_string(v);
    Note("%s: loaded=%d sections=%d hulls=%d names=%s", label, s.loaded ? 1 : 0, s.sections, s.hulls, names.c_str());
    Note("%s: diffuse widths=[%s ] texture filters=[%s ] data filters_diffuse=[%s ]", label, sizes.c_str(), filters.c_str(),
         data.c_str());
    Note("%s: isLamp=%d intensity=%.0f lightToggle=%d physmat=%d edible=%d toggleLight=%d lightComponent=%d bites=%d", label,
         s.isLamp ? 1 : 0, s.lampIntensity, s.lightToggleData ? 1 : 0, s.physicalMaterial, s.edible ? 1 : 0,
         s.toggleLight ? 1 : 0, s.hasLight ? 1 : 0, s.bites);
}

void Destroy(ue_wrap::CachedObjRef& ref) {
    if (void* const a = ref.Get()) E::DestroyActor(a);
    ref.Reset();
}

void Tick(coop::net::Session* session) {
    static const bool s_on = coop::config::ResolveEnum(::coop::config_registry::rows::model_import_probe) == "on";
    if (!s_on || g_done || !session || !coop::roster::LocalIsHost()) return;
    if (!g_started && !Start()) return;
    Step();
}

void ResetAll() {
    CleanUp();
    g_started = g_done = g_announced = false;
    g_bootMs = 0;
    g_index = 0;
    g_case = "-";
    g_unmeasured.clear();
    g_differs = nullptr;
    g_hints.clear();
    g_hintsSaid = 0;
}

}  // namespace coop::dev::model_import_probe::detail

namespace coop::dev::model_import_probe {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() { detail::ResetAll(); }

}  // namespace coop::dev::model_import_probe
