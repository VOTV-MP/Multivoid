// coop/dev/photo_story_drill.cpp -- see coop/dev/photo_story_drill.h.

#include "coop/dev/photo_story_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/photo/photo_story.h"
#include "coop/photo/photography_plus_sync.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/photography_plus.h"
#include "ue_wrap/devices/photography_plus_story.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <string>
#include <vector>

namespace coop::dev::photo_story_drill {
namespace {

namespace PP = ue_wrap::photography_plus;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;

constexpr const char*    kTag = "photo_story";
constexpr const wchar_t* kManager = L"newFrozenItemSpawnerHandler_C";
constexpr const wchar_t* kStill = L"prop_digcam_print_hell_frozen_C";
constexpr const wchar_t* kLoose = L"prop_digcam_print_hell_C";
constexpr const wchar_t* kBroken = L"prop_fax_child_C";
constexpr const wchar_t* kMended = L"prop_fax_C";
constexpr const wchar_t* kMark = L"unfrozeHellCam";
constexpr const wchar_t* kSwitch = L"storyEventsAvailable";
constexpr uint8_t        kKind = 2;
constexpr float          kFar = 4321.f, kPlace = 1717.f;
constexpr ULONGLONG      kPartMs = 20000;   // a part not seen by then is a fault
constexpr ULONGLONG      kBoundMs = 180000;  // INVALID past it

enum class Step { Wait, Place, Switch, Loose, Fax, Judge, Done };
Step        g_step = Step::Wait;
ULONGLONG   g_start = 0, g_since = 0;
size_t      g_loose = 0, g_mended = 0;
std::string g_faults;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::photo_story_drill);
    return mode;
}

void Say(RV::Outcome o, const std::string& why) {
    RV::Say(kTag, o, "%s", why.c_str());
    g_step = Step::Done;
}
void Next(Step s) {
    g_step = s;
    g_since = ::GetTickCount64();
}
bool Late() { return ::GetTickCount64() - g_since > kPartMs; }

// The live things of exactly this class that every player shares.
std::vector<void*> Shared(const wchar_t* cls) {
    struct Ask {
        std::vector<void*> found;
    } ask;
    if (void* const c = ue_wrap::object_index::ClassByName(cls))
        ue_wrap::object_index::ForEachInstance(
            c,
            [](void* ctx, void* obj, int32_t) {
                if (R::IsLive(obj) && coop::element::Registry::Get().EidForActor(obj) != coop::element::kInvalidId)
                    static_cast<Ask*>(ctx)->found.push_back(obj);
            },
            &ask);
    return ask.found;
}

bool Marked() {
    std::vector<PP::Value> all;
    PP::ReadAll(all);
    for (const PP::Value& v : all)
        if (v.id == kMark) return v.flag;
    return false;
}

void HostTick() {
    if (g_step == Step::Wait) {
        PP::TaskView v;
        void* const manager = ue_wrap::world_singleton::Find(kManager);
        void* const player = ue_wrap::vitals::LocalPawn();
        ue_wrap::FVector at{};
        if (!manager || !player || !PP::ReadTaskView(v) || !ue_wrap::engine::TryGetActorLocation(player, at)) return;
        g_loose = Shared(kLoose).size();
        g_mended = Shared(kMended).size();
        v.kind = kKind;
        v.maxDistance = kFar;
        v.land[1] = kPlace;
        at.X += 150.f;
        void* const cls = ue_wrap::object_index::ClassByName(kBroken);
        if (!PP::WriteTaskView(v) || !PP::RunStep(manager, L"spawnHellCamItems") || !cls || !ue_wrap::engine::SpawnActor(cls, at))
            return Say(RV::Outcome::Invalid, "the host's stage was not set");
        UE_LOGI("photo-story-drill: the host's stage is set (%zu loose, %zu mended before)", g_loose, g_mended);
        return Next(Step::Judge);
    }
    if (g_step != Step::Judge || !Marked() || !Shared(kStill).empty()) return;
    if (Shared(kLoose).size() != g_loose + 1 || Shared(kMended).size() != g_mended + 1) return;
    Say(RV::Outcome::Pass, "the client's delivery came loose here and its fax is mended here");
}

void Fault(const char* what) {
    if (!g_faults.empty()) g_faults += "; ";
    g_faults += what;
    UE_LOGW("photo-story-drill: %s", what);
}

void ClientTick() {
    void* const mod = PP::Actor();
    switch (g_step) {
    case Step::Wait:
        if (Shared(kStill).empty() || Shared(kBroken).empty()) return;   // the host's stage is not here yet
        g_loose = Shared(kLoose).size();
        g_mended = Shared(kMended).size();
        return Next(Step::Place);
    case Step::Place: {
        PP::TaskView v;
        const bool there = PP::ReadTaskView(v) && v.kind == kKind && v.maxDistance == kFar && v.land[1] == kPlace;
        if (!there && !Late()) return;
        if (!there) Fault("the photo task is judged by this copy's own place");
        if (!ue_wrap::field_io::WriteBoolProperty(mod, kSwitch, true)) return Say(RV::Outcome::Invalid, "the mod has no story switch");
        return Next(Step::Switch);
    }
    case Step::Switch: {
        if (::GetTickCount64() - g_since < 1000) return;
        int32_t off = -1;
        uint8_t mask = 0;
        if (!R::FindBoolProperty(R::ClassOf(mod), kSwitch, off, mask) || (static_cast<const uint8_t*>(mod)[off] & mask))
            Fault("this copy starts story events");
        if (!PP::RunStep(ue_wrap::world_singleton::Find(kManager), L"unfreezeHellCamItems"))
            return Say(RV::Outcome::Invalid, "the delivery's step did not run");
        return Next(Step::Loose);
    }
    case Step::Loose: {
        const bool loose = Marked() && Shared(kStill).empty() && Shared(kLoose).size() == g_loose + 1;
        if (!loose && !Late()) return;
        if (!loose) Fault("the delivery did not come loose for everybody");
        const std::vector<void*> broken = Shared(kBroken);
        void* const fn = broken.empty() ? nullptr : R::FindFunction(R::ClassOf(broken.back()), L"toolboxFix");
        ue_wrap::ParamFrame f(fn);
        if (!fn || !f.valid() || !ue_wrap::Call(broken.back(), f)) return Say(RV::Outcome::Invalid, "the fax was not mended");
        return Next(Step::Fax);
    }
    case Step::Fax:
        if (Shared(kMended).size() != g_mended + 1) {
            if (!Late()) return;
            Fault("the mended fax is this copy's own");
        }
        g_step = Step::Done;
        if (!g_faults.empty()) Say(RV::Outcome::Fail, g_faults);
        else UE_LOGI("photo-story-drill: the client's parts are all here");
        return;
    default: return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode() == "off" || !session || g_step == Step::Done || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !session->AnyWorldReadyPeer() : !(coop::net_pump::HasAnnouncedWorldReady() && coop::photography_plus_sync::Read().whole)) return;
    coop::photo_story::DevSetOff(Mode() == "red");
    if (!PP::Present()) return;
    if (g_start == 0) g_start = ::GetTickCount64();
    if (::GetTickCount64() - g_start > kBoundMs) return Say(RV::Outcome::Invalid, "a step never came");
    if (host) HostTick();
    else ClientTick();
}

void OnDisconnect() {
    if (Mode() == "off") return;
    coop::photo_story::DevSetOff(false);
    g_step = Step::Wait;
    g_start = 0;
    g_faults.clear();
}

}  // namespace coop::dev::photo_story_drill
