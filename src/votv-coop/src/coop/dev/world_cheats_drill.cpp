// coop/dev/world_cheats_drill.cpp -- see coop/dev/world_cheats_drill.h. The tick, the state and the verdict.

#include "coop/dev/world_cheats_drill.h"

#include "world_cheats_drill_detail.h"

#include "coop/cheats/cheat_request.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstring>

namespace coop::dev::world_cheats_drill {
namespace {
std::atomic<bool> g_soloWorld{false};   // set on the menu-autoload thread
}  // namespace

namespace detail {

bool SoloWorldSaid() { return g_soloWorld.load(std::memory_order_acquire); }

State g;

namespace RV = coop::rig_verdict;

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::world_cheats_drill);
        return v == "off" ? Arm::Off : v == "on" ? Arm::On : v == "own" ? Arm::Own : v == "join" ? Arm::Join
             : v == "sandbox" ? Arm::Sandbox : v == "solo" ? Arm::Solo : Arm::None;
    }();
    return arm;
}

const char* ArmName() {
    switch (ArmNow()) {
        case Arm::Off:     return "off";
        case Arm::On:      return "on";
        case Arm::Own:     return "own";
        case Arm::Join:    return "join";
        case Arm::Sandbox: return "sandbox";
        case Arm::Solo:    return "solo";
        default:           return "none";
    }
}

void Next() {
    ++g.step;
    g.stepAt = ::GetTickCount64();
    g.ticks = 0;
    UE_LOGI("%s %s: step %d", kTag, ArmName(), g.step);
}

namespace {

void End() {
    CleanUp();
    coop::cheats::SetResultObserver(nullptr);
    g.done = true;
}

}  // namespace

void Pass(const std::string& why) {
    UE_LOGI("%s %s PASS -- %s", kTag, ArmName(), why.c_str());
    RV::Say(kVerdict, RV::Outcome::Pass, "%s: %s", ArmName(), why.c_str());
    End();
}

void Fail(const std::string& why) {
    UE_LOGE("%s %s FAIL: %s", kTag, ArmName(), why.c_str());
    RV::Say(kVerdict, RV::Outcome::Fail, "%s: %s", ArmName(), why.c_str());
    End();
}

void Invalid(const std::string& why) {
    UE_LOGW("%s %s INVALID -- %s (step %d)", kTag, ArmName(), why.c_str(), g.step);
    RV::Say(kVerdict, RV::Outcome::Invalid, "%s: %s", ArmName(), why.c_str());
    End();
}

bool Wait(bool cond, const char* what) {
    if (cond) return true;
    if (g.stepAt == 0) g.stepAt = ::GetTickCount64();
    else if (::GetTickCount64() - g.stepAt > kBoundMs) Invalid(std::string("never: ") + what);
    return false;
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    using detail::Arm;
    const Arm arm = detail::ArmNow();
    if (arm == Arm::None || detail::g.done) return;
    if (arm == Arm::Solo) {
        if (!session) detail::SoloTick();
        return;
    }
    if (!session || !session->running()) return;
    // The rows a peer wrote go back before the run ends: a guest at its own last act, or on the host's word that the
    // arm is over, which the host says the frame its verdict stands.
    if (session->role() == coop::net::Role::Host) {
        detail::HostTick(*session);
        if (detail::g.done) drill_chat::Say("wcd end");
        return;
    }
    if (drill_chat::SeenHas("wcd end")) detail::g.done = true;
    else detail::PeerTick(*session);
    if (detail::g.done) detail::CleanUp();
}

void OnMilestone(const char* milestone) {
    if (milestone && std::strcmp(milestone, "solo-world") == 0) g_soloWorld.store(true, std::memory_order_release);
}

void OnDisconnect() {
    if (detail::ArmNow() == detail::Arm::None) return;
    coop::cheats::SetResultObserver(nullptr);
    detail::CleanUp();
    detail::g = detail::State{};
}

}  // namespace coop::dev::world_cheats_drill
