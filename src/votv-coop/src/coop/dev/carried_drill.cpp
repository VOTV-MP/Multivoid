// coop/dev/carried_drill.cpp -- the drill's entry, what its halves share and the HOST's half; see coop/dev/carried_drill.h.

#include "coop/dev/carried_drill.h"

#include "carried_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_packs.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/player_handshake.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::carried_drill {

namespace detail {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace ci = ue_wrap::container_inventory;
namespace CF = coop::dev::container_fixture;
namespace DC = coop::dev::drill_chat;
namespace HD = coop::dev::drill_hand;

constexpr float    kAheadCm = 100.f;   // the containers before the puppet
constexpr float    kSideCm  = 60.f;    // each to its own side of that point
constexpr float    kDropCm  = 30.f;
constexpr size_t   kMaxStanding = 512;
constexpr size_t   kListChars   = 60;

enum class Step : uint8_t { Arm, HandTake, HandShown, HandGone, Stand, Fill, Watch, Answer, Done };
Step     g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_nextMs = 0;
uint32_t g_firstGen = 0;   // the generation of the client's first life in slot 1
ue_wrap::CachedObjRef g_worn, g_pocket;
ue_wrap::CachedObjRef g_chest;   // carried_drill=old: the standing container an old bag names
std::string g_guid;              // the client's, whose stored profile that arm seeds
bool g_seeded = false;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }

// Every container standing here, one line each.
void Census(const char* when) {
    const std::vector<Standing> all = StandingContainers();
    UE_LOGI("[CARRIED-DRILL] host (%s): %zu container(s) stand here", when, all.size());
    for (const Standing& c : all) {
        int32_t count = -1;
        if (!ci::ReadStackCount(c.index, count)) count = -1;
        UE_LOGI("[CARRIED-DRILL] host (%s): %ls eid=%u index=%d count=%d%s", when, c.cls.c_str(), c.eid, c.index, count,
                c.own ? " (the host's own inventory)" : "");
    }
}

ue_wrap::FVector Offset(const ue_wrap::FVector& at, const ue_wrap::FVector& fwd, float side) {
    return coop::dev::drill_packs::SpotBefore(at, fwd, kAheadCm, side, kDropCm);
}

void* SpawnContainer(const wchar_t* path, const ue_wrap::FVector& at) {
    void* pack = nullptr;
    const CF::Spawned spawned = CF::Spawn(path, at, pack);
    if (spawned == CF::Spawned::NoClass) { Invalid("a container's class does not load"); return nullptr; }
    if (spawned != CF::Spawned::Ok) { Invalid("a fixture did not spawn as a container"); return nullptr; }
    return pack;
}

// drift, display: once the client has logged its array's length, the host's hand takes a gem box, as a player's hand item.
void StepHandTake() {
    if (!DC::SeenHas(kClientBefore)) {
        if (::GetTickCount64() - g_stepMs > kSettleBoundMs) Invalid("the client never said its world had settled");
        return;
    }
    LogStackLength("host", "before the hand step");
    if (!HD::TakeIntoHandNow(L"gembox", kBoxClass)) { Invalid("the gem box could not be taken into the hand"); return; }
    void* held = coop::hand_item::LocalHandActor();
    if (!held || R::ClassNameOf(held) != kBoxClass) { Invalid("the hand does not hold the gem box"); return; }
    int32_t index = -1;
    if (void* inv = ci::InventoryOf(held)) ci::StackIndexOf(inv, index);
    UE_LOGI("[CARRIED-DRILL] host: a gem box is in the host's hand, its index %d", index);
    Next(Step::HandShown);
}

void StepHandShown() {
    if (!DC::SeenHas(kClientShown)) {
        if (::GetTickCount64() - g_stepMs > kStepBoundMs)
            Invalid("the client never said its display of the hand's gem box had run its inventory's init");
        return;
    }
    if (!HD::TakeIntoHandNow(L"None", nullptr)) { Invalid("the hand could not be emptied"); return; }
    Next(Step::HandGone);
}

void StepHandGone() {
    if (!DC::SeenHas(kClientGone)) {
        if (::GetTickCount64() - g_stepMs > kStepBoundMs)
            Invalid("the client never said its display of the hand's gem box was gone");
        return;
    }
    LogStackLength("host", "after the hand step");
    Next(HandArmOnly() ? Step::Done : Step::Stand);
}

void StepStand(coop::net::Session* s) {
    if (!s->IsSlotWorldReady(1)) return;
    void* puppet = coop::puppet_drive::Puppet(1).GetActor();   // spawned once the peer's pose arrives
    ue_wrap::FVector at{};
    if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) return;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(puppet);
    void* worn = SpawnContainer(kPackPath, Offset(at, fwd, kSideCm));
    if (!worn) return;
    void* pocket = SpawnContainer(kBoxPath, Offset(at, fwd, -kSideCm));
    if (!pocket) return;
    g_worn.Set(worn);
    g_pocket.Set(pocket);
    if (OldArm()) {
        void* chest = SpawnContainer(kBoxPath, Offset(at, fwd, 2.f * kSideCm));
        if (!chest) return;
        g_chest.Set(chest);
    }
    g_guid = coop::player_handshake::GuidForSlot(1);
    g_firstGen = s->peerGenerationForSlot(1);
    Next(Step::Fill);
}

// Puts `fill` into `pack` and reads it back; false, the verdict said, when the pack did not end up holding exactly it.
bool FillPack(void* pack, const Fill& fill, void* itemCls) {
    const int added = CF::Fill(pack, itemCls, fill.count);
    void* inv = ci::InventoryOf(pack);
    std::vector<ue_wrap::save_record::SaveRecord> recs;
    if (added != fill.count || !inv || !ci::ReadContents(inv, recs, kMaxRecords) || !Holds(recs, fill)) {
        char why[160];
        std::snprintf(why, sizeof(why), "a container did not take its %d x %ls (put in %d, holds %s)", fill.count, fill.cls,
                      added, ClassList(recs).c_str());
        Invalid(why);
        return false;
    }
    return true;
}

void StepFill() {
    void* worn = g_worn.Get();
    void* pocket = g_pocket.Get();
    if (!worn || !pocket) { Invalid("a container died before it was filled"); return; }
    void* chest = OldArm() ? g_chest.Get() : nullptr;
    if (OldArm() && !chest) { Invalid("the chest died before it was filled"); return; }
    if (!CF::SlotBound(worn) || !CF::SlotBound(pocket) || (chest && !CF::SlotBound(chest))) {   // each one's own init binds its contents slot
        if (::GetTickCount64() - g_stepMs > kStepBoundMs) Invalid("a container's inventory never bound its contents slot");
        return;
    }
    void* discCls = ue_wrap::asset_load::LoadObjectByPath(kDiscPath);
    if (!FillPack(worn, kWornFill, R::FindClass(kWornFill.cls)) || !FillPack(pocket, kPocketFill, discCls)) return;
    if (chest && !FillPack(chest, kChestFill, R::FindClass(kChestFill.cls))) return;
    UE_LOGI("[CARRIED-DRILL] host: a backpack with %d x %ls and a gem box with %d x %ls stand before the client's puppet", kWornFill.count,
            kWornFill.cls, kPocketFill.count, kPocketFill.cls);
    Census("the fixture filled");
    LogStackLength("host", "the two containers filled");
    DC::SeenHas("CARRIED");   // the history records from the first read on: before the client's first ask
    Next(TakeArm() ? Step::Answer : Step::Watch);
}

}  // namespace

void Invalid(const char* why) {
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "host: %s", why);
    g_step = Step::Done;
}

bool TakeArm() {
    static const bool take = coop::config::ResolveEnum(::coop::config_registry::rows::carried_drill) == "hand";
    return take;
}

bool OldArm() {
    static const bool old = coop::config::ResolveEnum(::coop::config_registry::rows::carried_drill) == "old";
    return old;
}

bool HandArmOnly() {
    static const bool only = coop::config::ResolveEnum(::coop::config_registry::rows::carried_drill) == "display";
    return only;
}

bool HandArm() {
    static const bool drift = coop::config::ResolveEnum(::coop::config_registry::rows::carried_drill) == "drift";
    return drift || HandArmOnly();
}

int32_t LogStackLength(const char* peer, const char* when) {
    std::vector<ue_wrap::save_record::SaveRecord> none;
    int32_t length = -1;
    ci::ReadStack(-1, none, 0, length);   // no slot is asked for: the length is read either way
    UE_LOGI("[CARRIED-DRILL] %s (%s): GObjStack holds %d", peer, when, length);
    return length;
}

bool Holds(const std::vector<ue_wrap::save_record::SaveRecord>& recs, const Fill& fill) {
    if (recs.size() != static_cast<size_t>(fill.count)) return false;
    for (const auto& r : recs)
        if (r.className != fill.cls) return false;
    return true;
}

std::string ClassList(const std::vector<ue_wrap::save_record::SaveRecord>& recs) {
    std::vector<std::pair<std::wstring, int>> kinds;
    for (const auto& r : recs) {
        const auto it = std::find_if(kinds.begin(), kinds.end(), [&r](const auto& k) { return k.first == r.className; });
        if (it == kinds.end()) kinds.emplace_back(r.className, 1);
        else ++it->second;
    }
    std::string out;
    for (const auto& k : kinds) {
        if (!out.empty()) out += ", ";
        out += std::to_string(k.second) + "x ";
        for (const wchar_t c : k.first) out.push_back(static_cast<char>(c));   // a class name is ASCII
    }
    if (out.size() > kListChars) out = out.substr(0, kListChars) + "...";
    return out.empty() ? std::string("nothing") : out;
}

std::vector<Standing> StandingContainers() {
    std::vector<Standing> out;
    std::vector<void*> actors(kMaxStanding);
    const size_t n = ci::AllContainers(ue_wrap::world_singleton::Gamemode(), actors.data(), actors.size());
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        Standing c;
        c.cls = R::ClassNameOf(actors[i]);
        const auto eid = coop::element::Registry::Get().EidForActor(actors[i]);
        c.eid = eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
        void* inv = ci::InventoryOf(actors[i]);
        if (inv) {
            ci::StackIndexOf(inv, c.index);
            c.own = !ci::IsWorldInventory(inv);
        }
        out.push_back(std::move(c));
    }
    return out;
}

void HostTick(coop::net::Session* s) {
    if (g_step == Step::Done) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextMs) return;
    g_nextMs = now + kCheckEveryMs;
    switch (g_step) {
    case Step::Arm:
        if (!HandArm()) { StepStand(s); return; }
        DC::SeenHas(kClientBefore);   // the history records from the first read on: before the client's first line
        if (s->IsSlotWorldReady(1)) Next(Step::HandTake);
        return;
    case Step::HandTake:  StepHandTake(); return;
    case Step::HandShown: StepHandShown(); return;
    case Step::HandGone:  StepHandGone(); return;
    case Step::Stand:     StepStand(s); return;
    case Step::Fill:      StepFill(); return;
    case Step::Watch:   // the rejoin: the world the client is handed is this one
        if (OldArm() && !g_seeded && !s->IsSlotConnected(1)) {
            void* chest = g_chest.Get();
            if (!chest) { Invalid("the chest died before the seed"); return; }
            g_seeded = OldSeed(g_guid, chest);
            return;
        }
        if (s->IsSlotWorldReady(1) && s->peerGenerationForSlot(1) != g_firstGen) {
            if (OldArm() && !g_seeded) { Invalid("the client came back before its profile was seeded"); return; }
            Census("the client is back");
            g_step = OldArm() ? Step::Answer : Step::Done;
        }
        return;
    case Step::Answer:  // the client's asks, until the run ends
        if (TakeArm()) TakeHostTick();
        else OldHostTick(g_chest.Get());
        return;
    case Step::Done:  return;
    }
}

void HostReset() {
    if (g_step == Step::Watch || g_step == Step::Answer || g_step == Step::Done) return;   // the fixture stands: the rejoin meets it
    g_step = Step::Arm;
    g_stepMs = g_nextMs = 0;
    g_worn.Reset();
    g_pocket.Reset();
    g_chest.Reset();
    g_guid.clear();
    g_seeded = false;
}

}  // namespace detail

namespace {

bool Enabled() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::carried_drill) != "off";
    return on;
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!Enabled() || !s) return;
    if (s->role() == coop::net::Role::Host) detail::HostTick(s);
    else if (s->connected()) detail::ClientTick(s);
}

void OnDisconnect() {
    if (!Enabled()) return;
    detail::HostReset();
    detail::ClientReset();
}

}  // namespace coop::dev::carried_drill
