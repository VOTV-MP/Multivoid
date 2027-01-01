// coop/dev/walkie_battery_drill.cpp -- see coop/dev/walkie_battery_drill.h.

#include "coop/dev/walkie_battery_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/walkie_drill.h"
#include "coop/items/walkie_item.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/radio_tower.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cmath>
#include <string>

namespace coop::dev::walkie_battery_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace INV = ue_wrap::inventory;
namespace R   = ue_wrap::reflection;
namespace RV  = coop::rig_verdict;
namespace WK  = coop::voice::walkie;

constexpr const char*    kTag = "walkie-battery";
constexpr const wchar_t* kKey = L"walkie_battery_key";
constexpr ULONGLONG kSettleMs = 15000;   // the world's own loading and the voice's start
constexpr ULONGLONG kStepMs = 1500;      // past the bay's open moment and two polls
constexpr ULONGLONG kLeapMs = 300;       // one poll a leap of the clock
constexpr float kLeapDays = 0.04f;       // under what a poll takes for a clock set anew
constexpr int   kLeaps = 6;

int g_step = 0, g_leaps = 0, g_failed = 0;
ULONGLONG g_at = 0;
float g_roomWas = 0.f;

void Judge(bool ok, const char* step, const std::wstring& saw = {}) {
    if (!ok) ++g_failed;
    UE_LOGI("walkie-battery-drill: %s %s%s%ls", ok ? "ok" : "FAIL", step, saw.empty() ? "" : ": ", saw.c_str());
}

// The batteries in the personal store: how many of each kind, and the charge of them all.
struct Stock {
    int   batteries = 0, accumulators = 0;
    float charge = 0.f;
};
Stock Count() {
    const R::FName names[2] = {ue_wrap::fname_utils::StringToFName(L"batts"), ue_wrap::fname_utils::StringToFName(L"batt_a")};
    Stock s;
    for (const INV::NamedItem& i : INV::ItemsNamed(names, 2)) {
        ++(i.name ? s.accumulators : s.batteries);
        s.charge += i.charge;
    }
    return s;
}
Stock g_start;

struct Hand {
    std::wstring name, mesh;
    float charge = -1.f, fuel = -1.f;
};
float FuelOf(void* actor) {
    const int32_t at = R::FindPropertyOffset(R::ClassOf(actor), L"fuel");
    return at < 0 ? -1.f : *reinterpret_cast<const float*>(static_cast<const uint8_t*>(actor) + at);
}
Hand ReadHand() {
    Hand h;
    INV::EquipRecord rec;
    if (!INV::ReadHeldRecord(rec)) return h;
    h.name = rec.propName;
    if (rec.data.floats.size() > 1 && !rec.data.floats[1].empty()) h.charge = rec.data.floats[1][0];
    void* const actor = coop::hand_item::LocalHandActor();
    if (!actor) return h;
    h.mesh = ue_wrap::prop::GetShownMeshName(actor);
    h.fuel = FuelOf(actor);
    return h;
}

// The hand, the batteries gained since the start and the radio, all at once. `slack`: what the charge may have run meanwhile.
void JudgeAll(const char* step, const wchar_t* name, const wchar_t* mesh, float charge, int batteries, int accumulators, bool works,
              float slack = 1.5f) {
    const Hand h = ReadHand();
    const Stock s = Count();
    const int b = s.batteries - g_start.batteries, a = s.accumulators - g_start.accumulators;
    const bool ok = h.name == name && h.mesh == mesh && h.charge <= charge + 0.01f && h.charge >= charge - slack && h.fuel == h.charge &&
                    b == batteries && a == accumulators && WK::Works() == works;
    Judge(ok, step,
          h.name + L" in the hand, mesh " + h.mesh + L", charge " + std::to_wstring(h.charge) + L" (the actor's " + std::to_wstring(h.fuel) +
              L"), batteries " + std::to_wstring(b) + L", accumulators " + std::to_wstring(a) +
              (WK::Works() ? L", the radio works" : L", the radio is silent"));
}

void SetEnergy(void* ctx, void* actor) {
    const int32_t at = R::FindPropertyOffset(R::ClassOf(actor), L"energy");
    if (at >= 0) *reinterpret_cast<float*>(static_cast<uint8_t*>(actor) + at) = *static_cast<const float*>(ctx);
}

bool Give(const wchar_t* cls, float energy) {
    void* const player = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!player || !E::TryGetActorLocation(player, at)) return false;
    void* const item = ue_wrap::item_spawn::Spawn(cls, at, &SetEnergy, &energy);
    bool taken = false;
    return item && E::CallPutObjectInventory2(player, item, true, taken) && taken;
}

// The hand's charge as if it had run there: the record's and the actor's.
void SetCharge(float charge) {
    INV::WriteHeldFloat(1, 0, charge);
    void* const actor = coop::hand_item::LocalHandActor();
    const int32_t at = actor ? R::FindPropertyOffset(R::ClassOf(actor), L"fuel") : -1;
    if (at >= 0) *reinterpret_cast<float*>(static_cast<uint8_t*>(actor) + at) = charge;
}

void* PersonalInventory() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t at = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"playerContainer") : -1;
    void* const box = at >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(gm) + at) : nullptr;
    const int32_t in = box ? R::FindPropertyOffset(R::ClassOf(box), L"propInventory") : -1;
    return in >= 0 ? *reinterpret_cast<void**>(static_cast<uint8_t*>(box) + in) : nullptr;
}

bool Leap() {
    float total = 0.f, day = 0.f, scale = 0.f, length = 0.f;
    if (!ue_wrap::daynightcycle::ReadClock(total, day, scale) || !ue_wrap::daynightcycle::ReadMaxTime(length)) return false;
    ue_wrap::daynightcycle::ApplyClock(total + kLeapDays * length, day);
    return true;
}

// True at the end.
bool Step() {
    void* const inv = PersonalInventory();
    switch (g_step++) {
    case 0:
        if (void* const tower = ue_wrap::radio_tower::Instance()) ue_wrap::radio_tower::SetBroken(tower, false, false);
        g_start = Count();
        Judge(inv && ue_wrap::container_inventory::MaxVolume(inv, g_roomWas), "the personal store reads");
        Judge(drill_hand::TakeIntoHandNow(L"walkie", L"prop_C", nullptr, kKey), "one of an older save taken into the hand");
        return false;
    case 1:
        JudgeAll("an old one gets a full battery", L"walkie", L"walkie", 100.f, 0, 0, true);
        SetCharge(12.f);
        Judge(Give(L"prop_batts_acc_C", 80.f), "an accumulator of 80 in the inventory");
        Judge(walkie_drill::PressHandLmb(), "the left button pressed");
        return false;
    case 2:
        JudgeAll("the battery is out, with what it had", L"walkie_empty", L"walkie_empty", 0.f, 1, 1, false);
        Judge(std::fabs(Count().charge - g_start.charge - 92.f) < 1.5f, "the charges in the inventory", std::to_wstring(Count().charge));
        Judge(walkie_drill::PressHandRmb(), "the right button pressed with none in it");
        return false;
    case 3:
        JudgeAll("with no battery it does not switch on", L"walkie_empty", L"walkie_empty", 0.f, 1, 1, false);
        Judge(walkie_drill::PressHandLmb(), "the left button pressed");
        return false;
    case 4:
        JudgeAll("the most charged one is in, switched off", L"walkie_acc_off", L"walkie_off", 80.f, 1, 0, false);
        Judge(walkie_drill::PressHandRmb(), "the right button pressed");
        return false;
    case 5:
        JudgeAll("switched on", L"walkie_acc", L"walkie", 80.f, 1, 0, true);
        g_leaps = kLeaps;
        return false;
    case 6: {
        const float want = 80.f - kLeaps * kLeapDays * 20.f;
        JudgeAll("a quarter of a day costs its part", L"walkie_acc", L"walkie", want + 1.f, 1, 0, true, 2.5f);
        SetCharge(1.2f);
        g_leaps = 3;
        return false;
    }
    case 7:
        JudgeAll("flat, it switched itself off", L"walkie_acc_off", L"walkie_off", 0.f, 1, 0, false);
        Judge(walkie_drill::PressHandRmb(), "the right button pressed when flat");
        return false;
    case 8:
        JudgeAll("flat, it does not switch on", L"walkie_acc_off", L"walkie_off", 0.f, 1, 0, false);
        if (inv) ue_wrap::container_inventory::SetMaxVolume(inv, -1.f);
        Judge(walkie_drill::PressHandLmb(), "the left button pressed with no room");
        return false;
    case 9:
        JudgeAll("with no room the battery stays, the bay open", L"walkie_acc_open", L"walkie_open_acc", 0.f, 1, 0, false);
        if (inv) ue_wrap::container_inventory::SetMaxVolume(inv, g_roomWas);
        Judge(walkie_drill::PressHandLmb(), "the left button pressed with room again");
        return false;
    case 10:
        JudgeAll("then it comes out", L"walkie_empty", L"walkie_empty", 0.f, 1, 1, false);
        drill_hand::TakeIntoHandNow(L"None", nullptr);
        return false;
    default:
        return true;
    }
}

// ---- the pair ----

constexpr float     kPairCharge = 37.f, kPairSlack = 2.f;
constexpr ULONGLONG kPairBoundMs = 120000, kArriveMs = 8000;   // from the first look at it to a verdict against it

void ClientPairStep() {
    switch (g_step++) {
    case 0: {
        const float none = 0.f;
        Judge(drill_hand::TakeIntoHandNow(L"walkie_empty", L"prop_scubaTank_C", &none, kKey), "an empty one taken into the hand");
        Judge(Give(L"prop_batts_acc_C", kPairCharge), "an accumulator in the inventory");
        return;
    }
    case 1: Judge(walkie_drill::PressHandLmb(), "the left button pressed"); return;
    case 2: Judge(walkie_drill::PressHandRmb(), "the right button pressed"); return;
    case 6:
        UE_LOGI("walkie-battery-drill: the client throws it down");
        ue_wrap::component_calls::CallParamlessNamed(coop::players::Registry::Get().Local(), L"throwHoldingProp");
        return;
    default: return;
    }
}

bool IsSwitchedOn(void* actor) { return ue_wrap::prop::GetPropNameString(actor) == L"walkie_acc"; }

void FindThrown(void* ctx, void* obj, int32_t) {
    if (R::IsLive(obj) && !coop::hand_item::IsHandAxisActor(obj) && IsSwitchedOn(obj)) *static_cast<void**>(ctx) = obj;
}

// The host's two looks, one after the other: the copy in the client's hand, then the one on the ground.
bool HostPairStep(ULONGLONG now) {
    static ULONGLONG s_seen = 0;
    static float s_fuel = 0.f;   // as last read: a wrong one is judged though the client has let go of it by then
    void* actor = nullptr;
    if (g_step == 0) {
        actor = coop::hand_item::MirrorActorNow(1);
        if (actor && !IsSwitchedOn(actor)) actor = nullptr;
    } else if (void* const cls = ue_wrap::object_index::ClassByName(L"prop_scubaTank_C")) {
        ue_wrap::object_index::ForEachInstance(cls, &FindThrown, &actor);
    }
    if (!actor && !s_seen) return false;
    if (!s_seen) s_seen = now;
    if (actor) s_fuel = FuelOf(actor);
    const bool right = s_fuel <= kPairCharge + 0.1f && s_fuel >= kPairCharge - kPairSlack;
    if (!right && now - s_seen < kArriveMs) return false;
    s_seen = 0;
    Judge(right, g_step ? "the one thrown down has its charge" : "the one in the client's hand has its charge", std::to_wstring(s_fuel));
    return ++g_step == 2;
}

void PairTick(coop::net::Session* session) {
    static bool sDone = false;
    static ULONGLONG s_start = 0, s_next = 0;
    const bool host = session->role() == coop::net::Role::Host;
    if (sDone || (host ? !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady())) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!s_start) {
        s_start = now;
        s_next = now + (host ? 0 : kSettleMs);
    }
    if (now < s_next) return;
    s_next = now + (host ? 100 : kStepMs);
    if (!host) {
        ClientPairStep();
        return;
    }
    const bool late = now - s_start > kPairBoundMs;
    if (!HostPairStep(now) && !late) return;
    sDone = true;
    RV::Say(kTag, late ? RV::Outcome::Invalid : g_failed ? RV::Outcome::Fail : RV::Outcome::Pass, "the host's reading, %d failed", g_failed);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool sOn = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_battery_drill) != "off";
    static bool sDone = false;
    if (!sOn || sDone || !session || !session->running() || !coop::players::Registry::Get().Local()) return;
    static const bool sPair = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_battery_drill).rfind("pair", 0) == 0;
    if (sPair) {
        PairTick(session);
        return;
    }
    const ULONGLONG now = ::GetTickCount64();
    if (!g_at) g_at = now + kSettleMs;
    if (now < g_at) return;
    if (g_leaps > 0) {
        if (!Leap()) Judge(false, "the clock moves on");
        g_at = now + (--g_leaps ? kLeapMs : kStepMs);
        return;
    }
    g_at = now + kStepMs;
    sDone = Step();
    if (sDone) RV::Say(kTag, g_failed ? RV::Outcome::Fail : RV::Outcome::Pass, "%d failed", g_failed);
}

}  // namespace coop::dev::walkie_battery_drill
