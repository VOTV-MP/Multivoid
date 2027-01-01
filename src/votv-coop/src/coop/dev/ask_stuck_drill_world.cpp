// coop/dev/ask_stuck_drill_world.cpp -- what the ask-stuck drill puts into the world and presses there, the saved
// signals, mails and save it has the game make, and the things it has the guest watch while a cause is held: a chat
// line and a light switch's group.

#include "ask_stuck_drill_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/drill_packs.h"
#include "coop/dev/drill_props.h"
#include "coop/dev/prop_act_drill.h"  // kCrowbar, the act drill's pocketable target
#include "coop/element/registry.h"
#include "coop/interactables/interactable_sync.h"  // the light lanes' keys
#include "coop/player/players_registry.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/prop_element_tracker.h"  // the tracked keys

#include "ue_wrap/actors/inventory.h"  // the live save object
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/saved_signals.h"
#include "ue_wrap/desk/signal_dynamic.h"
#include "ue_wrap/devices/lightswitch.h"
#include "ue_wrap/world/email.h"

#include <cmath>
#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::ask_stuck_drill::detail {

namespace {

namespace R  = ue_wrap::reflection;
namespace LS = ue_wrap::lightswitch;
namespace DP = coop::dev::drill_props;
namespace CF = coop::dev::container_fixture;

constexpr float kAheadCm = 125.f;       // from the guest towards the host
constexpr float kPropGapCm = 60.f;      // crowbars side by side across that line
constexpr float kBoxAsideCm = 240.f;    // the box, past the last crowbar
constexpr float kLampAsideCm = 240.f;   // the lamps, past the first crowbar, one kPropGapCm from each other
constexpr uint8_t kLampUse = 5;         // the number of the desk lamp's action menu that flips it
constexpr float kFloorDownCm = 400.f;   // how far under the guest's middle the floor is looked for
constexpr float kMinColumnCm = 20.f;    // a floor nearer than this to the column's start is inside geometry
constexpr float kDropCm = 40.f;         // above the floor, so the prop settles
constexpr std::string_view kChatMark = "[ask-stuck drill]";
constexpr std::wstring_view kRowMark = L"askstuck_pause_";  // the drill's saved signals and mails: this, then n

std::wstring RowName(int n) { return std::wstring(kRowMark) + std::to_wstring(n); }

// The saved signal's name or the mail's topic at `index`, empty when unread.
std::wstring NameAt(bool mail, int32_t index) {
    if (mail) {
        ue_wrap::email::Row row;
        return ue_wrap::email::ReadRow(index, row) ? row.topic : std::wstring();
    }
    ue_wrap::signal_dynamic::Row row;
    return ue_wrap::saved_signals::ReadRow(index, row) ? row.name : std::wstring();
}

int32_t RowCount(bool mail) { return mail ? ue_wrap::email::EmailCount() : ue_wrap::saved_signals::Count(); }

// The point `aside` cm off the line from the guest to the host, kAheadCm along it from the guest: the guest takes, and
// on a loaded save the host stands at its bed, the guest at the gate, so the middle between them is no one's reach.
ue_wrap::FVector Beside(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, float aside) {
    const float x = me.X - guest.X, y = me.Y - guest.Y;
    const float len = std::sqrt(x * x + y * y);
    const float ux = len > 1.f ? x / len : 1.f, uy = len > 1.f ? y / len : 0.f;
    return {guest.X + ux * kAheadCm - uy * aside, guest.Y + uy * kAheadCm + ux * aside, guest.Z};
}

uint32_t HashOf(const std::wstring& key) {
    uint32_t h = 2166136261u;
    for (const wchar_t c : key) h = (h ^ static_cast<uint32_t>(c)) * 16777619u;
    h &= 0x00FFFFFFu;
    return h ? h : 1u;
}

// Every switch whose group the lanes name and whose breaker is on, so a use moves it. One walk of the object array.
template <class Fn>
void ForEachPoweredSwitch(Fn&& fn) {
    if (!LS::EnsureResolved() || !LS::EnsureSwitchResolved()) return;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* const o = R::ObjectAt(i);
        if (!o || !R::IsLive(o) || !LS::IsLightSwitch(o)) continue;
        void* const group = LS::SwitchRoot(o);
        bool breaker = false;
        if (!group || !LS::TryReadBreaker(group, breaker) || !breaker) continue;
        if (coop::interactable_sync::LightGroupKey(group).empty()) continue;
        const std::wstring key = coop::interactable_sync::LightSwitchKey(o);
        if (!key.empty()) fn(o, key);
    }
}

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

uint32_t EidOf(void* actor) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* CopyOf(uint32_t eid) {
    return eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(eid)) : nullptr;
}

uint32_t KeyHashOf(void* prop) {
    if (!prop || !R::IsLive(prop)) return 0;
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(prop);
    return key.empty() || key == L"None" ? 0u : HashOf(key);
}

void* CopyByKey(uint32_t hash) {
    if (!hash) return nullptr;
    std::vector<coop::prop_element_tracker::TrackedKeyEntry> entries;
    coop::prop_element_tracker::CollectTrackedKeyEntries(entries);
    for (const auto& e : entries)
        if (HashOf(e.key) == hash && R::IsLiveAt(e.actor, e.slot)) return e.actor;
    return nullptr;
}

size_t LocalRows() {
    size_t n = 0;
    std::vector<coop::element::Registry::ActorIdPair> rows;
    for (const auto type : {coop::element::ElementType::Prop, coop::element::ElementType::Decal}) {
        coop::element::Registry::Get().SnapshotActorsByType(type, rows);
        for (const auto& row : rows)
            if (!row.mirror) ++n;
    }
    return n;
}

void* SpawnCrowbar(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int index) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(coop::dev::prop_act_drill::detail::kCrowbar);
    if (!cls) return nullptr;
    const float aside = (static_cast<float>(index) - (kProps + 1) * 0.5f) * kPropGapCm;
    const ue_wrap::FVector at = Beside(me, guest, aside);
    void* out = nullptr;
    return DP::DropOnFloor(Me(), cls, nullptr, at.X, at.Y, at.Z, kFloorDownCm, kMinColumnCm, kDropCm, &out) ==
                   DP::Drop::Spawned
               ? out
               : nullptr;
}

void* SpawnBox(const ue_wrap::FVector& me, const ue_wrap::FVector& guest) {
    const ue_wrap::FVector at = Beside(me, guest, kBoxAsideCm);
    float floorZ = 0.f;
    if (!DP::FloorAt(Me(), at.X, at.Y, at.Z, kFloorDownCm, kMinColumnCm, &floorZ)) return nullptr;
    void* box = nullptr;
    return CF::Spawn(coop::dev::drill_packs::kBoxPath, {at.X, at.Y, floorZ + kDropCm}, box) == CF::Spawned::Ok ? box
                                                                                                           : nullptr;
}

void* SpawnLamp(const ue_wrap::FVector& me, const ue_wrap::FVector& guest, int lamp) {
    void* const cls = ue_wrap::item_spawn::LoadedClass(L"prop_deskLamp_C");
    if (!cls) return nullptr;
    const ue_wrap::FVector at = Beside(me, guest, -(kLampAsideCm + static_cast<float>(lamp) * kPropGapCm));
    void* out = nullptr;
    return DP::DropOnFloor(Me(), cls, nullptr, at.X, at.Y, at.Z, kFloorDownCm, kMinColumnCm, kDropCm, &out) ==
                   DP::Drop::Spawned
               ? out
               : nullptr;
}

bool PressLamp(void* lamp) {
    if (!lamp || !R::IsLive(lamp)) return false;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(lamp), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<uint8_t>(L"action", kLampUse);
    return ue_wrap::Call(lamp, f);
}

Miss StepBox(void* box, bool& filled, uint32_t& eid, bool& failed) {
    failed = false;
    eid = EidOf(box);
    if (!eid) return Miss::NoEid;
    if (!CF::SlotBound(box)) return Miss::Fill;
    if (!filled) {
        void* const disc = ue_wrap::asset_load::LoadObjectByPath(coop::dev::drill_packs::kDiscPath);
        filled = CF::Fill(box, disc, 1) == 1;
        failed = !filled;
        return failed ? Miss::Fill : Miss::ContentsNeverSent;
    }
    return coop::props::container_contents_sync::OwedToSlot(eid, kGuestSlot) ? Miss::ContentsNeverSent : Miss::None;
}

void* PickSwitch(uint32_t& hash) {
    void* best = nullptr;
    std::wstring bestKey;
    ForEachPoweredSwitch([&](void* sw, const std::wstring& key) {
        if (best && !(key < bestKey)) return;
        best = sw;
        bestKey = key;
    });
    hash = best ? HashOf(bestKey) : 0u;
    return best;
}

void* SwitchOfHash(uint32_t hash) {
    void* found = nullptr;
    if (!hash) return found;
    ForEachPoweredSwitch([&](void* sw, const std::wstring& key) {
        if (!found && HashOf(key) == hash) found = sw;
    });
    return found;
}

int GroupOn(void* sw) {
    void* const group = sw && R::IsLive(sw) ? LS::SwitchRoot(sw) : nullptr;
    bool on = false;
    if (!group || !LS::TryReadActive(group, on)) return -1;
    return on ? 1 : 0;
}

bool PressSwitch(void* sw) { return sw && R::IsLive(sw) && LS::CallUse(sw); }

void SayChat() { coop::chat_sync::QueueSend(std::string(kChatMark) + " a line while the cause is held"); }

bool ChatHere() {
    bool here = false;
    coop::chat_feed::ForEachRow([&](const coop::chat_feed::RowView& row) {
        if (row.line.find(kChatMark) != std::string_view::npos) here = true;
    });
    return here;
}

const char* MakeSignal(int n) { return MakeSignalNamed(RowName(n)); }

const char* MakeMail(int n) { return MakeMailNamed(RowName(n)); }

bool DeleteRow(bool mail, int n) { return DeleteNamed(mail, RowName(n)); }

const char* MakeSignalNamed(const std::wstring& name) {
    namespace SS = ue_wrap::saved_signals;
    if (!SS::EnsureResolved()) return "the saved-signal verbs are not resolved";
    ue_wrap::signal_dynamic::Row row;
    if (!SS::FirstOrdinarySignalName(row.signal)) return "no ordinary signal name to make a row of";
    row.name = row.id = name;
    row.level = 2;
    row.size = row.decoded = 10.f;
    row.date = 1;   // fixed: at the epoch the game would stamp the time, and one name would not be one content
    row.hasData = true;
    const ue_wrap::RowApply r = SS::ApplySaveSignal(row);
    return r.result == ue_wrap::RowApplyResult::Applied ? nullptr : r.why;
}

const char* MakeMailNamed(const std::wstring& name) {
    if (!ue_wrap::email::EnsureResolved()) return "the email verbs are not resolved";
    ue_wrap::email::Row row;
    row.topic = name;
    row.text = L"ask-stuck drill";
    const ue_wrap::RowApply r = ue_wrap::email::AddEmail(row);
    return r.result == ue_wrap::RowApplyResult::Applied ? nullptr : r.why;
}

bool DeleteNamed(bool mail, const std::wstring& name) {
    const int32_t count = RowCount(mail);
    for (int32_t i = 0; i < count; ++i) {
        if (NameAt(mail, i) != name) continue;
        return mail ? ue_wrap::email::DelEmail(i) : ue_wrap::saved_signals::DeleteSignal(i);
    }
    return false;
}

size_t RowsHere(bool mail, std::vector<int>& byN) {
    for (int& c : byN) c = 0;
    size_t all = 0;
    const int32_t count = RowCount(mail);
    for (int32_t i = 0; i < count; ++i) {
        const std::wstring name = NameAt(mail, i);
        if (name.compare(0, kRowMark.size(), kRowMark) != 0) continue;
        ++all;
        const unsigned long n = std::wcstoul(name.c_str() + kRowMark.size(), nullptr, 10);
        if (n < byN.size()) ++byN[n];
    }
    return all;
}

void NamesHere(bool mail, std::vector<std::wstring>& out) {
    out.clear();
    const int32_t count = RowCount(mail);
    for (int32_t i = 0; i < count; ++i) out.push_back(NameAt(mail, i));
}

bool SaveHostWorld() {
    void* const slot = ue_wrap::inventory::ResolveSaveSlot();
    void* const fn = slot ? R::FindFunction(R::ClassOf(slot), L"save") : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    f.Set<bool>(L"quicksave", false);
    f.Set<bool>(L"overwriteSubsave", true);   // with quicksave false: the loaded slot as named
    f.Set<bool>(L"isForcedSave", true);
    return f.valid() && ue_wrap::Call(slot, f);
}

}  // namespace coop::dev::ask_stuck_drill::detail
