// coop/photo/photo_story.cpp -- see coop/photo/photo_story.h.

#include "coop/photo/photo_story.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/props/prop_key_index.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/devices/photography_plus_story.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <map>

namespace coop::photo_story {
namespace {

namespace PP = ue_wrap::photography_plus;
namespace R  = ue_wrap::reflection;
namespace W  = coop::photo_progress_wire;
namespace sg = ue_wrap::script_gate;

constexpr int      kTag = 0x50505330;  // 'PPS0', and the step's row in the last digits
constexpr uint64_t kAskGapMs = 2000;   // a look asks again each frame until the host's answer is here
constexpr uint64_t kViewGapMs = 1000;
constexpr float    kSamePlace = 100.f; // cm between a hub here and on the host

UE_FACT_FN(kRowBox, "mod.photography_plus", L"newFrozenItemSpawnerHandler_C", L"unfreezeInitialCollectionItems", Declared);
UE_FACT_FN(kRowSpecial, "mod.photography_plus", L"newFrozenItemSpawnerHandler_C", L"unfreezeSpecialCamItems", Declared);
UE_FACT_FN(kRowHell, "mod.photography_plus", L"newFrozenItemSpawnerHandler_C", L"unfreezeHellCamItems", Declared);
UE_FACT_FN(kRowPower, "mod.photography_plus", L"cursedCamShutdownHandler_C", L"TriggerShutdown", Declared);
UE_FACT_FN(kRowPaper, "mod.photography_plus", L"prop_clipboard_paper_child_C", L"doTheThings", Declared);

struct Step {
    const ue_wrap::facts::Function* row;
    const wchar_t*                  cls;
    const wchar_t*                  fn;
    bool                            keyed;  // about one prop of many; else about the mod's one manager of the class
};
constexpr Step kSteps[] = {
    {&kRowBox, L"newFrozenItemSpawnerHandler_C", L"unfreezeInitialCollectionItems", false},
    {&kRowSpecial, L"newFrozenItemSpawnerHandler_C", L"unfreezeSpecialCamItems", false},
    {&kRowHell, L"newFrozenItemSpawnerHandler_C", L"unfreezeHellCamItems", false},
    {&kRowPower, L"cursedCamShutdownHandler_C", L"TriggerShutdown", false},
    {&kRowPaper, L"prop_clipboard_paper_child_C", L"doTheThings", true},
};
constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));

// A camera put in place of a false one, a certificate taken off its board, a fax mended, a bottle opened.
struct Act {
    const wchar_t* cls;
    const wchar_t* fn;
};
constexpr Act kActs[] = {
    {L"prop_camera_good_stalker_C", L"Replace Cam"},
    {L"prop_camera_good_stalker_fast_C", L"lookAt"},
    {L"prop_clipboard_paper_certificate_C", L"actionOptionIndex"},
    {L"prop_fax_child_C", L"toolboxFix"},
    {L"prop_canopener_beerzapper_C", L"playerHandUse_LMB"},
};

coop::net::Session* g_session = nullptr;
bool                g_watched = false;
bool                g_off = false;  // [dev]
uint64_t            g_nextView = 0;
W::Value            g_object, g_land;  // CLIENT: the host's view as it came
std::map<std::wstring, uint64_t> g_askedAt;

bool Sharing() { return g_session && g_session->running() && g_session->connected(); }
bool IsClient() { return Sharing() && g_session->role() == coop::net::Role::Client; }

sg::Verdict OnStep(const sg::Call& call) {
    const int at = call.tag - kTag;
    if (g_off || at < 0 || at >= kStepCount || !IsClient()) return sg::Verdict::Run;
    const Step& s = kSteps[at];
    const std::wstring key = s.keyed ? ue_wrap::prop::GetInteractableKeyString(call.object) : std::wstring();
    if (s.keyed && (key.empty() || key == L"None")) return sg::Verdict::Cancel;
    const uint64_t now = coop::net::NowMs();
    uint64_t& last = g_askedAt[s.fn + key];
    if (last == 0 || now - last >= kAskGapMs) {
        last = now;
        coop::photography_plus_sync::AskStep(s.fn, key);
        UE_LOGI("photo_story: CLIENT asks the host for '%ls' '%ls'", s.fn, key.c_str());
    }
    return sg::Verdict::Cancel;
}

bool Due() {
    const uint64_t now = coop::net::NowMs();
    if (now < g_nextView) return false;
    g_nextView = now + kViewGapMs;
    return true;
}

// The same place in all but where a turbine's hub stands, which each game measures for itself.
bool Same(const PP::TaskView& a, const PP::TaskView& b) {
    PP::TaskView c = b;
    if (a.turbine && b.turbine)
        for (int i = 0; i < 3; ++i)
            if (std::fabs(a.axis[i] - b.axis[i]) < kSamePlace) c.axis[i] = a.axis[i];
    const std::vector<W::Value> x = W::FromView(a), y = W::FromView(c);
    return x[0] == y[0] && x[1] == y[1];
}

void PutView() {
    PP::TaskView want, mine;
    if (!W::ToView(g_object, g_land, want) || !PP::ReadTaskView(mine) || Same(want, mine)) return;
    if (PP::WriteTaskView(want))
        UE_LOGI("photo_story: CLIENT the task's place is the host's (kind %u, within %.0f)", want.kind, want.maxDistance);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    bool ok = true;
    for (int i = 0; i < kStepCount; ++i) ok = sg::WatchName(*kSteps[i].row, kTag + i, &OnStep, nullptr) && ok;
    if (!ok) UE_LOGE("photo_story: a watch was refused -- a step a client sets off may run on its own copy");
}

void Tick() {
    if (g_off || !IsClient() || !PP::Present()) return;
    PP::LowerStorySwitches();
    if (Due()) PutView();
}

bool HostRun(const std::wstring& id, const std::wstring& key) {
    for (const Step& s : kSteps) {
        if (id != s.fn) continue;
        void* const obj = s.keyed ? coop::prop_key_index::Find(key) : ue_wrap::world_singleton::Find(s.cls);
        return obj && R::IsLive(obj) && R::ClassNameOf(obj) == s.cls && PP::RunStep(obj, s.fn);
    }
    return false;
}

std::vector<W::Value> HostView() {
    PP::TaskView v;
    if (g_off || !PP::ReadTaskView(v)) return {};
    return W::FromView(v);
}

bool HostViewDue() { return !g_off && Due(); }

void TakeView(const W::Value& v) {
    (v.id == W::kViewObject ? g_object : g_land) = v;
    g_nextView = 0;
}

bool IsPlayersAct(void* fn) {
    if (g_off || !fn) return false;
    static R::FName s_names[sizeof(kActs) / sizeof(kActs[0])] = {};
    const R::FName& n = R::NameOf(fn);
    for (size_t i = 0; i < sizeof(kActs) / sizeof(kActs[0]); ++i) {
        if (s_names[i].ComparisonIndex == 0) s_names[i] = ue_wrap::fname_utils::StringToFName(kActs[i].fn);
        if (n.ComparisonIndex != s_names[i].ComparisonIndex || n.Number != s_names[i].Number) continue;
        void* const owner = R::OuterOf(fn);
        if (owner && R::NameEquals(R::NameOf(owner), kActs[i].cls)) return true;
    }
    return false;
}

void OnDisconnect() {
    g_nextView = 0;
    g_object = {};
    g_land = {};
    g_askedAt.clear();
}

void DevSetOff(bool off) { g_off = off; }

}  // namespace coop::photo_story
