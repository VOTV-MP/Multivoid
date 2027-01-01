// coop/dev/walkie_drill.cpp -- see coop/dev/walkie_drill.h.

#include "coop/dev/walkie_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/items/walkie_item.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_item_pose.h"
#include "coop/player/players_registry.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/radio_tower.h"
#include "ue_wrap/world/store_catalog.h"

#include <windows.h>

#include <string>

namespace coop::dev::walkie_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace RT = ue_wrap::radio_tower;
namespace WK = coop::voice::walkie;

constexpr ULONGLONG kSettleMs = 15000;   // the world's own loading and the voice's start
constexpr ULONGLONG kStepMs = 1500;
constexpr const wchar_t* kKey = L"walkie_drill_key";   // the item's own key, which a switch keeps

int g_step = 0, g_failed = 0;
ULONGLONG g_at = 0;
bool g_towerWas = false;

void Judge(bool ok, const char* step, const std::wstring& saw = {}) {
    if (!ok) ++g_failed;
    UE_LOGI("walkie-drill: %s %s%s%ls", ok ? "ok" : "FAIL", step, saw.empty() ? "" : ": ", saw.c_str());
}

std::wstring HandMesh() {
    void* const hand = coop::hand_item::LocalHandActor();
    return hand ? ue_wrap::prop::GetShownMeshName(hand) : L"no hand actor";
}

void JudgeHand(const char* step, const wchar_t* name, bool works) {
    ue_wrap::inventory::EquipRecord rec;
    ue_wrap::inventory::ReadHeldRecord(rec);
    const std::wstring held = rec.propName, mesh = HandMesh();
    Judge(held == name && mesh == name && rec.data.key == kKey && WK::Works() == works, step,
          held + L" (" + rec.data.key + L")" + L" in the hand, mesh " + mesh + (WK::Works() ? L", the radio works" : L", the radio is silent"));
}

bool Step() {
    void* const tower = RT::Instance();
    switch (g_step) {
    case 0: {
        const auto* const row = ue_wrap::store_catalog::Find(L"walkie");
        Judge(coop::walkie_item::Installed() && row, "the item tables and the shop have it");
        RT::State st{};
        g_towerWas = tower && RT::Read(tower, st) && st.isBroken;
        Judge(tower != nullptr, "the tower is there", g_towerWas ? L"broken" : L"working");
        if (g_towerWas) RT::SetBroken(tower, false, false);
        Judge(!WK::Works(), "no radio without one");
        Judge(drill_hand::TakeIntoHandNow(L"walkie", L"prop_C", nullptr, kKey), "taken into the hand");
        return false;
    }
    case 1: {
        float at[3]{}, rot[3]{};   // where the hand shows it, from the eye: nobody sees this run
        void* const hand = coop::hand_item::LocalHandActor();
        if (hand && coop::hand_item_pose::MeasureLocalHoldRelative(coop::players::Registry::Get().Local(), hand, at, rot))
            UE_LOGI("walkie-drill: seen from the eye at (%.1f, %.1f, %.1f), turned (%.1f, %.1f, %.1f)", at[0], at[1], at[2],
                    rot[0], rot[1], rot[2]);
        JudgeHand("switched on as bought", L"walkie", true);
        Judge(PressHandRmb(), "the right button pressed");
        return false;
    }
    case 2:
        JudgeHand("switched off", L"walkie_off", false);
        Judge(PressHandRmb(), "the right button pressed again");
        return false;
    case 3:
        JudgeHand("switched on again", L"walkie", true);
        if (tower) RT::SetBroken(tower, true, false);
        return false;
    case 4:
        JudgeHand("the tower broken", L"walkie", false);
        if (tower) RT::SetBroken(tower, false, false);
        return false;
    case 5:
        JudgeHand("the tower repaired", L"walkie", true);
        drill_hand::TakeIntoHandNow(L"None", nullptr);
        return false;
    default:
        Judge(!WK::Works(), "no radio once it is gone");
        if (tower && g_towerWas) RT::SetBroken(tower, true, false);
        return true;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool sOn = coop::config::ResolveFlag(::coop::config_registry::rows::walkie_drill);
    static bool sDone = false;
    if (!sOn || sDone || !session || !session->running()) return;
    if (!coop::players::Registry::Get().Local()) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_at) g_at = now + kSettleMs;
    if (now < g_at) return;
    g_at = now + kStepMs;
    sDone = Step();
    ++g_step;
    if (sDone) UE_LOGI("rig: VERDICT walkie-drill %s (%d failed)", g_failed ? "FAIL" : "PASS", g_failed);
}

namespace {

bool PressHand(const wchar_t* verb) {
    void* const hand = coop::hand_item::LocalHandActor();
    void* const player = coop::players::Registry::Get().Local();
    void* const fn = hand && player ? R::FindDispatchFunctionCached(R::ClassOf(hand), verb) : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<void*>(L"Player", player);
    return f.valid() && ue_wrap::Call(hand, f);
}

}  // namespace

bool PressHandRmb() { return PressHand(L"playerHandUse_RMB"); }
bool PressHandLmb() { return PressHand(L"playerHandUse_LMB"); }

}  // namespace coop::dev::walkie_drill
