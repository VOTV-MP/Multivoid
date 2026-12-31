// coop/items/player_profile_convert.cpp -- see player_profile_convert.h.

#include "player_profile_convert.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"   // the old drill's red arm
#include "coop/items/inventory_wire.h"
#include "coop/items/save_record_wire.h"  // SerNested, the measure of what a container holds
#include "coop/player/player_profile_store.h"  // KeepOriginal
#include "coop/props/prop_synth_key.h"  // RandomKeyString, the fresh key of a re-keyed record
#include "coop/session/host_world_settle.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace coop::player_profile_convert {
namespace {

namespace CI = ue_wrap::container_inventory;
namespace SR = ue_wrap::save_record;
namespace W  = coop::inventory_wire;
namespace PS = coop::player_profile_store;

constexpr size_t kSlotReadCap = 16384;   // records of one claimed slot read for the slots they name
constexpr size_t kSlotCarried = 512;     // records of one slot a container carries

// The slots the profiles converted in this hosted world took.
std::unordered_set<int32_t> g_converted;
// Per guid, the containers emptied that its guest has not been told of.
std::unordered_map<std::string, int> g_untold;
// Per guid whose old profile could not be kept, when its conversion is asked again.
std::unordered_map<std::string, std::chrono::steady_clock::time_point> g_keepRetry;
constexpr auto kKeepRetry = std::chrono::seconds(5);

// The red arm of carried_drill=old (never set): the conversion takes no slot as claimed.
bool RedClaimOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::carried_claim_off);
    return off;
}

// The GObjStack index a container's record names, or -1.
int32_t NamedBy(const SR::SaveRecord& r) {
    return CI::CarriesInventoryIndex(r) && CI::ResolveContainerRecord(r) ? r.ints[0][0] : -1;
}

// Every slot the hosted world already has an owner for: a standing container's, one named by the host's own records, one
// named by a record inside either, and one a converted profile took. False while the world cannot be read.
bool Claimed(std::unordered_set<int32_t>& out) {
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    if (!gamemode || !CI::AllContainersResolved(gamemode)) return false;
    static void* s_containers[coop::host_world_settle::kContainerCap];
    const size_t n = CI::AllContainers(gamemode, s_containers, coop::host_world_settle::kContainerCap);
    if (n >= coop::host_world_settle::kContainerCap) return false;
    ue_wrap::inventory::PlayerInventory host;
    if (!ue_wrap::inventory::ReadAll(host)) return false;

    std::vector<int32_t> open;
    const auto claim = [&out, &open](int32_t index) {
        if (index >= 0 && out.insert(index).second) open.push_back(index);
    };
    for (size_t i = 0; i < n; ++i) {
        int32_t index = -1;
        if (CI::StackIndexOf(CI::InventoryOf(s_containers[i]), index)) claim(index);
    }
    for (const auto& r : host.inventory) claim(NamedBy(r));
    for (const auto& e : host.equipment) claim(NamedBy(e.data));
    for (const auto& e : host.hold) claim(NamedBy(e.data));
    std::vector<SR::SaveRecord> inside;
    while (!open.empty()) {
        const int32_t index = open.back();
        open.pop_back();
        int32_t length = 0;
        if (!CI::ReadStack(index, inside, kSlotReadCap, length)) continue;
        for (const auto& r : inside) claim(NamedBy(r));
    }
    for (const int32_t index : g_converted) out.insert(index);
    return true;
}

// One record of a version 3 profile. A container that names a slot nothing claims gets that slot's records; else, or when
// it lies at the depth limit with records in it, it is carried with none, so its own init does not fill it anew. One that
// names none was never set up and stays as it is. A container that comes back empty is added to `lost`.
void Convert(SR::SaveRecord& r, int depth, std::unordered_set<int32_t>& claimed, Taken& taken, size_t& records,
             std::vector<Lost>& lost) {
    if (!CI::CarriesInventoryIndex(r) || !CI::ResolveContainerRecord(r)) return;
    const int32_t index = r.ints[0][0];
    CI::ClearInventoryIndex(r);
    r.nestedCarried = true;
    std::vector<SR::SaveRecord> inside;
    int32_t length = 0;
    if (index < CI::kPersonalSlots || claimed.count(index) != 0 || !CI::ReadStack(index, inside, kSlotCarried, length) ||
        (depth >= CI::kMaxNestDepth && !inside.empty()) || records + inside.size() > W::kMaxNestedRecords) {
        lost.push_back({r.className, index, false});
        return;
    }
    claimed.insert(index);
    taken[&r] = index;
    records += inside.size();
    r.nested = std::move(inside);
    for (auto& child : r.nested) Convert(child, depth + 1, claimed, taken, records, lost);
}

// The slots of `r` and of everything inside it.
void GiveBack(const SR::SaveRecord& r, Taken& taken) {
    taken.erase(&r);
    for (const auto& child : r.nested) GiveBack(child, taken);
}

// A profile from before the lane moved onto the carried store. Its equipment and hold are the player's own; its
// inventory third is the projection, so it goes, and the vitals it never held start from the game's defaults. What
// stays is re-keyed: those files' starter items were copied under the HOST's keys.
void LiftProjection(coop::player_profile::Profile& p) {
    p.items.inventory.clear();
    p.hasVitals = ue_wrap::vitals::ReadDefaults(p.vitals);  // those files held none, and no pose
    for (auto* arr : {&p.items.equipment, &p.items.hold})
        for (auto& e : *arr) {
            if (e.data.className.empty()) continue;
            e.propKey = coop::prop_synth_key::RandomKeyString();
            e.data.key = e.propKey;
            if (CI::ResolveContainerRecord(e.data)) CI::ClearInventoryIndex(e.data);
        }
}

}  // namespace

bool FitBytes(coop::player_profile::Profile& p, size_t bound, Taken& taken, std::vector<Lost>& lost) {
    std::vector<uint8_t> bytes;
    while (W::Serialize(p).size() > bound) {
        SR::SaveRecord* largest = nullptr;
        size_t most = 0;
        coop::player_profile::ForEachRecord(p, [&](SR::SaveRecord& r) {
            if (r.nested.empty()) return;
            bytes.clear();
            coop::save_record_wire::SerNested(bytes, r);
            if (bytes.size() > most) {
                most = bytes.size();
                largest = &r;
            }
        });
        if (!largest) return false;
        lost.push_back({largest->className, -1, true});
        GiveBack(*largest, taken);
        largest->nested.clear();
    }
    return true;
}

Stored KeepThenWrite(const std::string& guid, coop::player_profile::Profile& p, const Taken& taken,
                     const std::vector<Lost>& lost, std::vector<uint8_t>& blob, int& emptied,
                     std::chrono::steady_clock::time_point now, bool (*keep)(const std::string& guid)) {
    // Nothing of the player's is thrown away: the old profile is kept whole before one with an empty container can
    // replace it.
    if (!lost.empty() && !keep(guid)) {
        g_keepRetry[guid] = now + kKeepRetry;
        return Stored::NotKept;
    }
    g_keepRetry.erase(guid);
    for (const Lost& l : lost) {
        if (l.didNotFit)
            UE_LOGW("player_inventory: a stored '%ls' comes back empty: it did not fit", l.className.c_str());
        else
            UE_LOGW("player_inventory: a stored '%ls' comes back empty: its slot %d is not this player's to take",
                    l.className.c_str(), l.slot);
    }
    emptied = static_cast<int>(lost.size());
    for (const auto& t : taken) g_converted.insert(t.second);
    blob = W::Serialize(p);
    if (emptied > 0) g_untold[guid] = emptied;
    return Stored::Converted;
}

Step AfterAsk(coop::inventory_wait::OpenWait& open, PS::Found found, Stored stored,
              std::chrono::steady_clock::time_point now, PS::Why& why) {
    const bool busy = found == PS::Found::Busy;
    if (busy || (found == PS::Found::Yes && stored == Stored::NotKept)) {
        why = busy ? PS::Why::CannotOpen : PS::Why::NotKept;
        return open.Over(now) ? Step::HoldBack : Step::Wait;
    }
    const bool usable = found == PS::Found::Yes && (stored == Stored::Current || stored == Stored::Converted);
    if (usable || found == PS::Found::Absent) open.Clear();
    return Step::GoOn;
}

Stored BringUp(const std::string& guid, std::vector<uint8_t>& blob, int& emptied,
               std::chrono::steady_clock::time_point now) {
    emptied = 0;
    if (!blob.empty() && blob.front() > W::kVersion) return Stored::Newer;  // the first byte is the version
    const auto retry = g_keepRetry.find(guid);
    if (retry != g_keepRetry.end() && now < retry->second) return Stored::NotKept;
    coop::player_profile::Profile p;
    uint8_t version = 0;
    if (!W::Deserialize(blob, p, &version)) return Stored::Unreadable;
    if (version == W::kVersion) return Stored::Current;
    Taken taken;
    std::vector<Lost> lost;  // said once the old profile is kept
    if (version == W::kVersionProjection) {
        LiftProjection(p);
    } else {
        // A half-loaded world has not listed its containers, and a slot one of them owns would read as free.
        std::unordered_set<int32_t> claimed;
        if (!coop::host_world_settle::Settled() || !Claimed(claimed)) return Stored::NotYet;
        if (RedClaimOff()) claimed.clear();
        size_t records = 0;
        for (auto& r : p.items.inventory) Convert(r, 0, claimed, taken, records, lost);
        for (auto& e : p.items.equipment) Convert(e.data, 0, claimed, taken, records, lost);
        for (auto& e : p.items.hold) Convert(e.data, 0, claimed, taken, records, lost);
    }
    if (!FitBytes(p, W::kMaxProfileBytes, taken, lost)) return Stored::Unreadable;
    return KeepThenWrite(guid, p, taken, lost, blob, emptied, now, &PS::KeepOriginal);
}

uint8_t Untold(const std::string& guid) {
    const auto it = g_untold.find(guid);
    return it == g_untold.end() ? 0 : static_cast<uint8_t>((std::min)(it->second, 255));
}

void Told(const std::string& guid) { g_untold.erase(guid); }

void ForgetWorld(uint32_t) {
    g_converted.clear();
    g_untold.clear();
    g_keepRetry.clear();
}

}  // namespace coop::player_profile_convert
