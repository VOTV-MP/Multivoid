// coop/dev/hand_tool_drill.cpp -- see coop/dev/hand_tool_drill.h.

#include "coop/dev/hand_tool_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // hand_tool_drill
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/hand_tool_show.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::hand_tool_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace CC = ue_wrap::component_calls;
namespace N  = coop::net;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace HT = coop::hand_tool_show;

enum class Arm { Off, Play, Join };
Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::hand_tool_drill);
        return v == "play" ? Arm::Play : v == "join" ? Arm::Join : Arm::Off;
    }();
    return a;
}

constexpr const char* kTag     = "htool";
constexpr const char* kHead    = "[HTOOL-DRILL] ";
constexpr uint64_t    kBoundMs = 180000;   // any wait: past it the run says INVALID, never a verdict
constexpr const wchar_t* kFlameRow = L"flamethrower";
constexpr const wchar_t* kFlameCls = L"prop_flamethrower_C";
constexpr const wchar_t* kCrankRow = L"flashlight_c";
constexpr const wchar_t* kCrankCls = L"prop_equipment_flashlight_c_C";

enum class Step { Wait, Take, Use, Release, TakeCrank, Crank, Joiner, Done };
Step g_step = Step::Wait;
uint64_t g_stepMs = 0;
HT::Counts g_base{};

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return g_stepMs && ::GetTickCount64() - g_stepMs > kBoundMs; }
void End(RV::Outcome o, const std::string& why) {
    UE_LOGI("%s%s", kHead, why.c_str());
    RV::Say(kTag, o, "%s", why.c_str());
    Next(Step::Done);
}

// Whether slot 1's hand copy is a flamethrower, and whether its flame's effect is active.
bool FlameCopy(bool& active) {
    void* const m = coop::hand_item::MirrorActorForSlot(1);
    if (!m || R::ToString(R::NameOf(R::ClassOf(m))) != kFlameCls) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(m), L"eff_flamethrower");
    void* const eff = off >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(m) + off) : nullptr;
    return eff && CC::IsActive(eff, active);
}

// The local hand's own verb, as the player's input runs it. `player` null for a verb that takes none.
bool RunHandVerb(const wchar_t* verb, void* player) {
    void* const held = coop::hand_item::LocalHandActor();
    if (!held) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(held), verb));
    if (!f.valid() || (player && !f.Set<void*>(L"player", player))) return false;
    return ue_wrap::Call(held, f);
}

// ---- HOST ----
void HostTick(N::Session& s, Arm arm) {
    bool active = false;
    switch (g_step) {
    case Step::Wait:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(1) || !DC::SeenHas("htool c1 ready")) return;
        g_base = HT::GetCounts();
        Next(Step::Use);
        return;
    case Step::Use:
        // The client's state left ahead of its word on the same lane.
        if (!DC::SeenHas("htool c1 flame on") || !FlameCopy(active)) break;
        if (!active)
            return End(RV::Outcome::Fail, "the client lit its flamethrower and the host's copy of its hand shows no flame");
        if (arm == Arm::Join) {
            Next(Step::Joiner);
            return;
        }
        DC::Say("htool saw flame on");
        Next(Step::Release);
        return;
    case Step::Release:
        if (!DC::SeenHas("htool c1 flame off") || !FlameCopy(active)) break;
        if (HT::Lit(1, N::kHandToolFlame))
            return End(RV::Outcome::Fail, "the client let its flamethrower go and the host still holds its flame lit");
        // A particle component stays active until its last particles die.
        if (active) break;
        DC::Say("htool saw flame off");
        Next(Step::Crank);
        return;
    case Step::Crank:
        if (!DC::SeenHas("htool c1 cranked")) break;
        if (HT::GetCounts().cues == g_base.cues)
            return End(RV::Outcome::Fail, "the client cranked its flashlight and the host showed no crank");
        return End(RV::Outcome::Pass, "the client's flame was lit and put out on the host's copy of its hand, and its crank shown");
    case Step::Joiner: {
        // The joiner reads no chat from before it came, so it is told once its world is up.
        static bool named = false;
        if (!named && s.IsSlotWorldReady(2)) {
            DC::Say("htool armed2");
            named = true;
        }
        std::string rest;
        if (!DC::SeenRestOf("htool c2 flame=", &rest)) break;
        return End(rest == "1" ? RV::Outcome::Pass : RV::Outcome::Fail,
                   "a flame lit before the join: the joiner's copy of that hand flame=" + rest);
    }
    default:
        return;
    }
    if (Expired()) End(RV::Outcome::Invalid, "the other side's word, or its hand's copy, never came");
}

// ---- CLIENTS ----
void ClientTick(Arm arm, uint8_t me) {
    void* const player = coop::players::Registry::Get().Local();
    if (g_step == Step::Wait) {
        if (!coop::net_pump::HasAnnouncedWorldReady() || !player) return;
        if (me == 1) DC::Say("htool c1 ready");
        Next(me == 1 ? Step::Take : Step::Joiner);
        return;
    }
    if (g_step == Step::Joiner) {   // slot 2 alone, the join arm's joiner
        if (arm != Arm::Join || me != 2 || !DC::SeenHas("htool armed2")) {
            if (Expired()) Next(Step::Done);
            return;
        }
        // The host's state for a joiner left ahead of the word that armed it.
        bool active = false;
        if (!HT::Lit(1, N::kHandToolFlame)) DC::Say("htool c2 flame=0");
        else if (FlameCopy(active) && active) DC::Say("htool c2 flame=1");
        else {
            if (Expired()) Next(Step::Done);
            return;
        }
        Next(Step::Done);
        return;
    }
    if (me != 1 || !player) return;
    if (Expired()) {   // the host's own bound says INVALID
        Next(Step::Done);
        return;
    }
    switch (g_step) {
    case Step::Take:
        if (!coop::dev::drill_hand::TakeIntoHandNow(kFlameRow, kFlameCls)) return Next(Step::Done);
        Next(Step::Use);
        return;
    case Step::Use:
        if (!coop::hand_item::OwnAnnounced(kFlameCls)) return;
        if (!RunHandVerb(L"playerHandUse_LMB", player)) return Next(Step::Done);
        DC::Say("htool c1 flame on");
        Next(arm == Arm::Join ? Step::Done : Step::Release);
        return;
    case Step::Release:
        if (!DC::SeenHas("htool saw flame on")) return;
        if (!RunHandVerb(L"playerHandRelease_LMB", player)) return Next(Step::Done);
        DC::Say("htool c1 flame off");
        Next(Step::TakeCrank);
        return;
    case Step::TakeCrank:
        if (!DC::SeenHas("htool saw flame off")) return;
        if (!coop::dev::drill_hand::TakeIntoHandNow(kCrankRow, kCrankCls)) return Next(Step::Done);
        Next(Step::Crank);
        return;
    case Step::Crank:
        if (!coop::hand_item::OwnAnnounced(kCrankCls)) return;
        if (!RunHandVerb(L"crank", nullptr)) return Next(Step::Done);
        DC::Say("htool c1 cranked");
        Next(Step::Done);
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(N::Session* s) {
    const Arm arm = ArmOf();
    if (arm == Arm::Off || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (s->role() == N::Role::Host) HostTick(*s, arm);
    else ClientTick(arm, static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId()));
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Wait;
    g_stepMs = 0;
}

}  // namespace coop::dev::hand_tool_drill
