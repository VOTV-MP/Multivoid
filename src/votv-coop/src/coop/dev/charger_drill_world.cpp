// coop/dev/charger_drill_world.cpp -- what the charger drill puts into the world and what it reads there.

#include "charger_drill_detail.h"

#include "coop/element/registry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_act_run.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::charger_drill::detail {

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;

constexpr wchar_t kChargerClass[] = L"prop_batteryCharger_C";
constexpr wchar_t kBatteryClass[] = L"prop_batts_acc_C";
constexpr int kActPutIn = 4;

R::InstanceOffset s_slot[kSlots] = {R::InstanceOffset(L"b1"), R::InstanceOffset(L"b2"), R::InstanceOffset(L"b3"),
                                    R::InstanceOffset(L"b4")};
R::InstanceOffset s_plugged(L"plugged");
R::InstanceOffset s_looking(L"lookingAt");
R::InstanceOffset s_energy(L"energy");

float g_spawnEnergy = 0.f;   // what the battery being spawned is written with

void* ClassOfName(const wchar_t* name) {
    namespace CR = ue_wrap::class_resolve;
    if (void* const c = OI::ClassByName(name)) return c;
    const CR::Resolved r = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return r.state == CR::ClassState::Found ? r.cls : nullptr;
}

// Spawn `className` as the host's own; `beforeFinish` writes the deferred actor's fields, false refusing the spawn.
void* Spawn(const wchar_t* className, const ue_wrap::FVector& at, bool (*beforeFinish)(void*)) {
    void* const cls = ClassOfName(className);
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    const bool written = beforeFinish(a);
    if (!E::FinishDeferredSpawn(a, at, rot)) return nullptr;
    if (written) return a;
    E::DestroyActor(a);
    return nullptr;
}

bool Standing(void* charger) {
    ue_wrap::prop::WriteFrozen(charger, true);
    return true;
}

bool Charged(void* battery) {
    const int32_t off = s_energy.Of(battery);
    if (off < 0) return false;
    *reinterpret_cast<float*>(static_cast<char*>(battery) + off) = g_spawnEnergy;
    return true;
}

bool IsBattery(void* actor) {
    return actor && R::IsLive(actor) && coop::hand_item::ClassNameIsA(R::ClassNameOf(actor), kBatteryClass);
}

void Collect(void* ctx, void* obj, int32_t) {
    if (!R::IsDefaultObject(obj) && R::IsLive(obj)) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
}

// The batteries of this player's inventory, as key and energy.
struct Stored {
    std::wstring key;
    float energy = -1.f;
};
bool ReadStored(std::vector<Stored>& out) {
    out.clear();
    ue_wrap::inventory::LivePersonalStore store;
    if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return false;
    for (const auto& r : store.records) {
        if (r.className != kBatteryClass) continue;
        // prop_batts_acc saves its energy as its own record level's one float.
        out.push_back({r.key, r.floats.size() > 1 && !r.floats[1].empty() ? r.floats[1][0] : -1.f});
    }
    return true;
}

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

uint32_t EidOf(void* actor) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* SpawnCharger(const ue_wrap::FVector& at) { return Spawn(kChargerClass, at, &Standing); }

void* SpawnBattery(const ue_wrap::FVector& at, float energy) {
    g_spawnEnergy = energy;
    return Spawn(kBatteryClass, at, &Charged);
}

bool ReadSlots(void* charger, Slots& out) {
    if (!charger) return false;
    for (int i = 0; i < kSlots; ++i) {
        const int32_t off = s_slot[i].Of(charger);
        if (off < 0) return false;
        out.b[i] = *reinterpret_cast<const float*>(static_cast<const char*>(charger) + off);
    }
    const int32_t off = s_plugged.Of(charger);
    if (off < 0) return false;
    out.plugged = *reinterpret_cast<const int32_t*>(static_cast<const char*>(charger) + off);
    return true;
}

bool GroundBetween(const ue_wrap::FVector& a, const ue_wrap::FVector& b, float aside, ue_wrap::FVector& out) {
    const float x = b.X - a.X, y = b.Y - a.Y;
    const float len = std::sqrt(x * x + y * y);
    const float nx = len > 1.f ? -y / len : 1.f, ny = len > 1.f ? x / len : 0.f;
    const float feet = a.Z - E::GetActorCharacterHalfHeight(Me());
    // Either side of the line, the asked one first.
    for (const float side : {aside, -aside}) {
        const ue_wrap::FVector at{(a.X + b.X) * 0.5f + nx * side, (a.Y + b.Y) * 0.5f + ny * side, a.Z};
        ue_wrap::trace::Hit ground;
        if (!ue_wrap::trace::LineHitStatDyn(Me(), {at.X, at.Y, at.Z + 50.f}, {at.X, at.Y, at.Z - 250.f}, &ground) ||
            !ground.blocked)
            continue;
        const float up = ground.point.Z - feet;
        if (up < -20.f || up > 60.f) continue;
        out = {at.X, at.Y, ground.point.Z + 10.f};
        return true;
    }
    return false;
}

bool PressSlot(void* charger, int slot) {
    const int32_t off = charger ? s_looking.Of(charger) : -1;
    if (off < 0 || !Me()) return false;
    int32_t* const looking = reinterpret_cast<int32_t*>(static_cast<char*>(charger) + off);
    const int32_t was = *looking;
    *looking = slot;
    const bool ran = coop::prop_act_run::RunAction(charger, kActPutIn, Me());
    *looking = was;
    return ran;
}

bool HandEmpty() {
    E::MainPlayerGrabState hands{};
    return E::ReadMainPlayerGrabState(Me(), hands) && !hands.holdingActor;
}

bool HandBattery(float* energy) {
    E::MainPlayerGrabState hands{};
    if (!E::ReadMainPlayerGrabState(Me(), hands) || !IsBattery(hands.holdingActor)) return false;
    if (!energy) return true;
    const int32_t off = s_energy.Of(hands.holdingActor);
    *energy = off < 0 ? -1.f : *reinterpret_cast<const float*>(static_cast<const char*>(hands.holdingActor) + off);
    return true;
}

bool HoldBattery(void* battery) {
    bool collected = false;
    return battery && E::CallMainPlayerHoldObject(Me(), battery, collected);
}

bool InventoryKeys(std::vector<std::wstring>& out) {
    out.clear();
    std::vector<Stored> now;
    if (!ReadStored(now)) return false;
    for (const Stored& s : now) out.push_back(s.key);
    return true;
}

bool InventoryNew(const std::vector<std::wstring>& baseline, std::vector<float>& energies) {
    energies.clear();
    std::vector<Stored> now;
    if (!ReadStored(now)) return false;
    std::vector<std::wstring> left = baseline;   // each baseline key accounts for one record
    for (const Stored& s : now) {
        const auto it = std::find(left.begin(), left.end(), s.key);
        if (it != left.end()) left.erase(it);
        else energies.push_back(s.energy);
    }
    return true;
}

void WorldBatteries(std::vector<void*>& out) {
    out.clear();
    OI::DrainAll();
    if (void* const cls = OI::ClassByName(kBatteryClass)) OI::ForEachInstance(cls, &Collect, &out);
    void* axis[1 + coop::players::kMaxPeers];
    const size_t n = coop::hand_item::CollectHandAxisActors(axis, 1 + coop::players::kMaxPeers);
    out.erase(std::remove_if(out.begin(), out.end(),
                             [&](void* a) { return std::find(axis, axis + n, a) != axis + n; }),
              out.end());
}

int WorldNew(const std::vector<ue_wrap::CachedObjRef>& baseline) {
    std::vector<void*> now;
    WorldBatteries(now);
    int fresh = 0;
    for (void* const a : now)
        if (std::none_of(baseline.begin(), baseline.end(), [a](const ue_wrap::CachedObjRef& r) { return r.Get() == a; }))
            ++fresh;
    return fresh;
}

}  // namespace coop::dev::charger_drill::detail
