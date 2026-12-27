// coop/items/walkie_item.cpp -- see coop/items/walkie_item.h.

#include "coop/items/walkie_item.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/items/walkie_behind.h"
#include "coop/items/walkie_rows.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/daynightcycle.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace coop::walkie_item {
namespace {

namespace INV = ue_wrap::inventory;
namespace R   = ue_wrap::reflection;
namespace SG  = ue_wrap::script_gate;
namespace WR  = coop::walkie_rows;
using coop::hint_feed::Kind;
using WR::Cell;
using WR::Look;
using WR::State;

UE_FACT_FN(kRowHandRmb, "walkie_item", L"prop_C", L"playerHandUse_RMB", Declared);
UE_FACT_FN(kRowHandLmb, "walkie_item", L"prop_scubaTank_C", L"playerHandUse_LMB", Declared);
UE_FACT_FN(kRowLoad, "walkie_item", L"prop_scubaTank_C", L"loadData", Declared);
constexpr int kTagRmb = 0x574C4B54, kTagLmb = 0x574C4B55, kTagLoad = 0x574C4B56;  // 'WLKT' and on

constexpr float kStandbyPerDay = 20.f, kTalkPerDay = 60.f;   // percent of a full battery in one day of the game
constexpr float kStep = 1.f;          // the charge is written this many percent at a time: each write is a changed inventory
constexpr float kLongestLeap = 0.05f; // of a day between two polls: past it the clock was set, not run
constexpr float kLow = 20.f, kVeryLow = 5.f;
constexpr ULONGLONG kBayMs = 500;     // how long the bay stands open with the battery in it

// The two items that fit, by their Cell.
struct CellItem {
    Cell           cell;
    const wchar_t* row;
    const wchar_t* cls;
};
constexpr CellItem kCells[] = {{Cell::Battery, L"batts", L"prop_batts_C"}, {Cell::Accumulator, L"batt_a", L"prop_batts_acc_C"}};
constexpr float kLeastCharge = 1.f;   // a battery under it is as good as empty

bool g_watched = false;
std::vector<INV::NamedItem> g_carried;    // the walkie-talkies on the player, as the last look read them

// A battery's change under way: the bay of the walkie-talkie of `key` is open, and at `at` it gives its battery or closes on it.
enum class Then : uint8_t { Nothing, TakeOut, Close };
struct Change {
    Then         then = Then::Nothing;
    ULONGLONG    at = 0;
    std::wstring key;
};
Change g_change;

float g_clockWas = -1.f;   // the game's clock at the last poll
float g_owed = 0.f;        // spent and not yet written

// [dev] walkie_battery_drill's reds: "red", "red_spend" and "pair_red".
bool Red(const char* arm) {
    static const std::string s_arm = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_battery_drill);
    return s_arm == arm;
}

float ChargeOf(const INV::EquipRecord& r) {
    return r.data.floats.size() > 1 && !r.data.floats[1].empty() ? r.data.floats[1][0] : 0.f;
}

void Restate(ue_wrap::save_record::SaveRecord& rec, State s, float charge) {
    const std::wstring name = WR::NameOf(s);
    rec.className = WR::kClass;
    if (rec.names.empty()) rec.names.emplace_back();
    if (rec.names[0].empty()) rec.names[0].emplace_back();
    rec.names[0][0] = name;   // the name the actor loads; the tag a player gave it follows it
    if (rec.floats.size() < 2) rec.floats.resize(2);
    rec.floats[1].assign(1, charge);
}

// The hand emptied, then filled: the end of the item held blanks the slot, so the new record is written after it. Each rebuild is
// the game's own, and the new hand item is announced as any other.
bool HoldAs(const INV::EquipRecord& held, State s, float charge) {
    void* const player = coop::players::Registry::Get().Local();
    INV::EquipRecord next = held;
    next.propName = WR::NameOf(s);
    Restate(next.data, s, Red("pair_red") ? WR::kFull : charge);
    const auto rebuild = [&](const INV::EquipRecord& rec) {
        return INV::WriteHeldRecord(rec) && ue_wrap::engine::CallMainPlayerUpdateHold(player);
    };
    if (player && rebuild(INV::EquipRecord{}) && rebuild(next)) return true;
    INV::WriteHeldRecord(held);
    UE_LOGW("walkie_item: %ls did not reach the hand (%ls stays)", next.propName.c_str(), held.propName.c_str());
    return false;
}

bool ReadHeld(INV::EquipRecord& held, State& s) { return INV::ReadHeldRecord(held) && WR::StateOf(held.propName, s); }

void Sound(const wchar_t* path, ue_wrap::GcPin& pin, float volume, float pitch) {
    void* const player = coop::players::Registry::Get().Local();
    if (!pin.Held()) pin.Pin(ue_wrap::asset_load::LoadObjectByPath(path));
    if (player && pin.Held()) ue_wrap::engine::PlaySound2D(player, pin.Raw(), volume, pitch, 0.f, false);
}
void Click(float pitch) {
    static ue_wrap::GcPin s_pin;
    Sound(L"/Game/audio/sort/buttonlong10.buttonlong10", s_pin, 0.6f, pitch);
}
void Clack() {
    static ue_wrap::GcPin s_pin;
    Sound(L"/Game/audio/effects/fleshlightReload.fleshlightReload", s_pin, 0.7f, 1.f);
}

void SayCharge(const char* msgid, float charge, Kind kind) {
    char line[256];
    if (l10n::Fmt(line, sizeof(line), l10n::T(msgid), static_cast<int>(std::ceil(charge))) > 0) coop::hint_feed::Say(line, kind);
}

// ---- the right button: on and off ----

void Switch() {
    INV::EquipRecord held;
    State s;
    if (!ReadHeld(held, s)) return;
    const float charge = ChargeOf(held);
    if (s.cell == Cell::None) {
        coop::hint_feed::Say(l10n::T("There is no battery in the walkie-talkie. LMB puts one in."), Kind::Refusal);
        return;
    }
    const bool on = s.look != Look::On;
    if (on && charge <= 0.f) {
        coop::hint_feed::Say(l10n::T("The walkie-talkie's battery is flat. LMB takes it out."), Kind::Refusal);
        return;
    }
    g_change = {};
    if (!HoldAs(held, {s.cell, on ? Look::On : Look::Off}, charge)) return;
    Click(on ? 1.15f : 0.85f);
    if (on) SayCharge(L10N_MARK("Walkie-talkie switched on, battery %1$d%%"), charge, Kind::Confirm);
    else coop::hint_feed::Say(l10n::T("Walkie-talkie switched off"), Kind::Confirm);
    UE_LOGI("walkie_item: switched %s at %.0f%%", on ? "on" : "off", charge);
}

// ---- the left button: the battery ----

const CellItem& ItemOf(Cell c) { return kCells[c == Cell::Accumulator ? 1 : 0]; }

void SetEnergy(void* ctx, void* actor) {
    const int32_t at = R::FindPropertyOffset(R::ClassOf(actor), L"energy");
    if (at >= 0) *reinterpret_cast<float*>(static_cast<uint8_t*>(actor) + at) = *static_cast<const float*>(ctx);
}

// A battery of `charge` into the inventory, as the game's own flashlight gives its old one back.
bool Pocket(Cell cell, float charge) {
    void* const player = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!player || !ue_wrap::engine::TryGetActorLocation(player, at)) return false;
    void* const battery = ue_wrap::item_spawn::Spawn(ItemOf(cell).cls, at, &SetEnergy, &charge);
    if (!battery) return false;
    bool taken = false;
    if (ue_wrap::engine::CallPutObjectInventory2(player, battery, true, taken) && taken) return true;
    if (R::IsLive(battery)) ue_wrap::engine::DestroyActor(battery);
    return false;
}

void TakeBatteryOut(const INV::EquipRecord& held, State s) {
    const float charge = ChargeOf(held);
    if (!HoldAs(held, {Cell::None, Look::Open}, 0.f)) return;
    if (Pocket(s.cell, charge)) {
        SayCharge(L10N_MARK("Battery taken out, %1$d%% left in it"), charge, Kind::Confirm);
        UE_LOGI("walkie_item: a battery of %.0f%% taken out", charge);
        return;
    }
    INV::EquipRecord empty;
    State e;
    if (ReadHeld(empty, e)) HoldAs(empty, {s.cell, Look::Open}, charge);
    coop::hint_feed::Say(l10n::T("No room in the inventory for the battery."), Kind::Refusal);
}

// The most charged battery or accumulator the player carries.
bool FindBattery(INV::NamedItem& best, Cell& cell) {
    static R::FName s_names[2]{};
    for (int i = 0; i < 2; ++i)
        if (!s_names[i].ComparisonIndex) s_names[i] = ue_wrap::fname_utils::StringToFName(kCells[i].row);
    best.charge = kLeastCharge;
    bool found = false;
    for (const INV::NamedItem& b : INV::ItemsNamed(s_names, 2)) {
        if (b.held || !b.hasCharge || b.key.empty() || b.charge < best.charge || (found && b.charge == best.charge)) continue;
        best = b;
        cell = kCells[b.name].cell;
        found = true;
    }
    return found;
}

void PutBatteryIn(const INV::EquipRecord& held) {
    INV::NamedItem battery;
    Cell cell{};
    if (!FindBattery(battery, cell)) {
        coop::hint_feed::Say(l10n::T("You carry no charged battery for the walkie-talkie. The shop sells them."), Kind::Refusal);
        return;
    }
    if (!Red("red") && !INV::TakeOutByKey(battery.key)) {
        UE_LOGW("walkie_item: the inventory did not give the battery '%ls'", battery.key.c_str());
        return;
    }
    if (!HoldAs(held, {cell, Look::Open}, battery.charge)) {
        if (!Pocket(cell, battery.charge)) UE_LOGE("walkie_item: a battery of %.0f%% is lost", battery.charge);
        return;
    }
    Clack();
    g_change = {Then::Close, ::GetTickCount64() + kBayMs, held.data.key};
    UE_LOGI("walkie_item: a battery of %.0f%% put in", battery.charge);
}

void ChangeBattery() {
    INV::EquipRecord held;
    State s;
    if (g_change.then != Then::Nothing || !ReadHeld(held, s)) return;
    if (s.cell == Cell::None) {
        PutBatteryIn(held);
    } else if (s.look == Look::Open) {
        TakeBatteryOut(held, s);
    } else if (HoldAs(held, {s.cell, Look::Open}, ChargeOf(held))) {
        Clack();
        g_change = {Then::TakeOut, ::GetTickCount64() + kBayMs, held.data.key};
    }
}

void FinishChange() {
    if (g_change.then == Then::Nothing || ::GetTickCount64() < g_change.at) return;
    const Change c = g_change;
    g_change = {};
    INV::EquipRecord held;
    State s;
    // Put away or dropped meanwhile, it stays open as it is, and either button takes it from there.
    if (!ReadHeld(held, s) || held.data.key != c.key || s.cell == Cell::None || s.look != Look::Open) return;
    if (c.then == Then::TakeOut) {
        TakeBatteryOut(held, s);
        return;
    }
    const float charge = ChargeOf(held);
    if (!HoldAs(held, {s.cell, Look::Off}, charge)) return;
    Click(0.85f);
    SayCharge(L10N_MARK("Battery put in, %1$d%%. RMB switches the walkie-talkie on."), charge, Kind::Confirm);
}

// ---- the watches ----

bool IsOurs(void* hand) { return WR::Added() && coop::hand_item::IsLocalHandViewActor(hand) && IsWalkieName(INV::ReadHeldItemName().c_str()); }

// A press runs inside the hand item's own body and what it does destroys that actor, so it waits for the next task.
SG::Verdict OnHandRmb(const SG::Call& call) {
    if (IsOurs(call.object)) ue_wrap::game_thread::Post(&Switch);
    return SG::Verdict::Run;
}

// The class's own verb would empty the walkie-talkie into a scuba mask.
SG::Verdict OnHandLmb(const SG::Call& call) {
    if (!IsWalkieName(ue_wrap::prop::GetPropNameString(call.object).c_str())) return SG::Verdict::Run;
    if (IsOurs(call.object)) ue_wrap::game_thread::Post(&ChangeBattery);
    return SG::Verdict::Cancel;
}

float* FuelOf(void* actor) {
    const int32_t at = R::FindPropertyOffset(R::ClassOf(actor), L"fuel");
    return at < 0 ? nullptr : reinterpret_cast<float*>(static_cast<uint8_t*>(actor) + at);
}

// The gauge on the display of a walkie-talkie that is on, wherever it stands and whoever holds it.
void ShowCharge(void* actor) {
    State s;
    const float* const fuel = FuelOf(actor);
    if (!fuel || !WR::StateOf(ue_wrap::prop::GetPropNameString(actor), s) || s.look != Look::On) return;
    if (void* const display = WR::Display(*fuel))
        ue_wrap::engine::SetComponentMaterial(ue_wrap::prop::GetStaticMesh(actor), WR::kDisplaySlot, display);
}

void OnLoaded(const SG::Call& call) { ShowCharge(call.object); }

// ---- the poll ----

// One of an older save has no charge in its record: it is made one with a full battery.
void MendOld(const INV::NamedItem& item) {
    State s = WR::StateAt(item.name);
    if (s.cell == Cell::None) s = {Cell::Battery, Look::Off};
    bool ok = false;
    if (item.held) {
        INV::EquipRecord held;
        ok = INV::ReadHeldRecord(held) && HoldAs(held, s, WR::kFull);
    } else {
        ue_wrap::save_record::SaveRecord rec;
        ok = INV::ReadByKey(item.key, rec);
        if (ok) {
            Restate(rec, s, WR::kFull);
            ok = INV::ReplaceByKey(item.key, rec);
        }
    }
    UE_LOGI("walkie_item: a walkie-talkie of an older save %s a full battery", ok ? "gets" : "did NOT get");
}

// In a nightmare there is none, even one that would not stay behind.
void LookOver() {
    g_carried = WR::Added() && !ue_wrap::sleep::IsDreaming() ? INV::ItemsNamed(WR::Names(), WR::kCount) : std::vector<INV::NamedItem>{};
}

INV::NamedItem* InUse() {
    for (INV::NamedItem& i : g_carried)
        if (i.hasCharge && i.charge > 0.f && WR::StateAt(i.name).look == Look::On) return &i;
    return nullptr;
}

// Down to nothing, it switches itself off.
void WriteCharge(INV::NamedItem& item, float charge) {
    item.charge = charge;
    const State s = WR::StateAt(item.name);
    if (item.held) {
        INV::EquipRecord held;
        if (charge <= 0.f) {
            if (INV::ReadHeldRecord(held)) HoldAs(held, {s.cell, Look::Off}, 0.f);
            return;
        }
        INV::WriteHeldFloat(1, 0, charge);
        void* const hand = coop::hand_item::LocalHandActor();
        float* const fuel = hand && IsWalkieName(ue_wrap::prop::GetPropNameString(hand).c_str()) ? FuelOf(hand) : nullptr;
        if (fuel) {
            *fuel = charge;
            ShowCharge(hand);
        }
        return;
    }
    ue_wrap::save_record::SaveRecord rec;
    if (charge > 0.f) {
        INV::WriteFloatByKey(item.key, 1, 0, charge);
    } else if (INV::ReadByKey(item.key, rec)) {
        Restate(rec, {s.cell, Look::Off}, 0.f);
        INV::ReplaceByKey(item.key, rec);
    }
}

void Spend(bool heard) {
    float total = 0.f, day = 0.f, scale = 0.f, length = 0.f;
    if (!ue_wrap::daynightcycle::ReadClock(total, day, scale) || !ue_wrap::daynightcycle::ReadMaxTime(length) || length <= 0.f) return;
    const float days = g_clockWas < 0.f ? 0.f : (total - g_clockWas) / length;
    g_clockWas = total;
    INV::NamedItem* const item = InUse();
    if (!item || Red("red_spend") || days <= 0.f || days > kLongestLeap) return;
    g_owed += days * (heard ? kTalkPerDay : kStandbyPerDay);
    if (g_owed < kStep && g_owed < item->charge) return;
    const float was = item->charge, now = (std::max)(0.f, was - g_owed);
    g_owed = 0.f;
    WriteCharge(*item, now);
    if (now <= 0.f) {
        Click(0.6f);
        coop::hint_feed::Say(l10n::T("The walkie-talkie's battery is flat: it switched itself off."), Kind::Notice);
        UE_LOGI("walkie_item: the battery ran flat");
    } else if ((was > kLow && now <= kLow) || (was > kVeryLow && now <= kVeryLow)) {
        SayCharge(L10N_MARK("Walkie-talkie: %1$d%% of the battery left"), now, Kind::Notice);
    }
}

}  // namespace

void Install() {
    WR::Add();
    if (g_watched || !SG::IsInstalled()) return;
    g_watched = true;
    if (!SG::WatchName(kRowHandRmb, kTagRmb, &OnHandRmb, nullptr))
        UE_LOGE("walkie_item: the hand's right button is not watched; a walkie-talkie cannot be switched");
    if (!SG::WatchName(kRowHandLmb, kTagLmb, &OnHandLmb, nullptr))
        UE_LOGE("walkie_item: the hand's left button is not watched; a walkie-talkie's battery cannot be changed");
    if (!SG::WatchName(kRowLoad, kTagLoad, nullptr, &OnLoaded))
        UE_LOGE("walkie_item: the item's load is not watched; a walkie-talkie's display shows no gauge");
}

bool Installed() { return WR::Added(); }

bool IsWalkieName(const wchar_t* name) {
    State s;
    return name && WR::StateOf(name, s);
}

Carried LocalCarries() {
    Carried best = Carried::None;
    for (const INV::NamedItem& i : g_carried) {
        const bool live = i.charge > 0.f && WR::StateAt(i.name).cell != Cell::None;
        best = (std::max)(best, !live ? Carried::Flat : WR::StateAt(i.name).look == Look::On ? Carried::On : Carried::Off);
    }
    return best;
}

void Tick(bool needed, bool heard) {
    coop::walkie_behind::Tick(ue_wrap::sleep::IsDreaming());
    FinishChange();
    LookOver();
    for (const INV::NamedItem& i : g_carried) {
        if (i.hasCharge) continue;
        MendOld(i);
        LookOver();
        break;   // one a poll: the list is read anew after each
    }
    if (needed) Spend(heard);
    else g_clockWas = -1.f;
}

void OnDisconnect() {
    coop::walkie_behind::OnDisconnect();
    g_change = {};
    g_carried.clear();
    g_clockWas = -1.f;
    g_owed = 0.f;
}

void OnLanguageChanged() { WR::RewriteTexts(); }

}  // namespace coop::walkie_item
