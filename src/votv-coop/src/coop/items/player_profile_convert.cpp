// coop/items/player_profile_convert.cpp -- see player_profile_convert.h.

#include "player_profile_convert.h"

#include "coop/items/inventory_wire.h"
#include "coop/props/prop_synth_key.h"  // RandomKeyString, the fresh key of a re-keyed record
#include "coop/session/host_world_settle.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace coop::player_profile_convert {
namespace {

namespace CI = ue_wrap::container_inventory;
namespace SR = ue_wrap::save_record;
namespace W  = coop::inventory_wire;

constexpr size_t kSlotReadCap = 16384;   // records of one claimed slot read for the slots they name
constexpr size_t kSlotCarried = 512;     // records of one slot a container carries

// The slots the profiles converted in this hosted world took.
std::unordered_set<int32_t> g_converted;
// Per guid, the containers emptied that its guest has not been told of.
std::unordered_map<std::string, int> g_untold;

// The GObjStack index a container's record names, or -1.
int32_t NamedBy(const SR::SaveRecord& r) {
    return CI::IsContainerRecord(r) && CI::CarriesInventoryIndex(r) ? r.ints[0][0] : -1;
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

// One record of a version 3 profile. A container that names a slot nothing claims gets that slot's records; else it is
// carried with none, so its own init does not fill it anew. One that names none was never set up and stays as it is.
void Convert(SR::SaveRecord& r, int depth, std::unordered_set<int32_t>& claimed, size_t& taken, int& emptied) {
    if (!CI::IsContainerRecord(r) || !CI::CarriesInventoryIndex(r)) return;
    const int32_t index = r.ints[0][0];
    CI::ClearInventoryIndex(r);
    r.nestedCarried = true;
    std::vector<SR::SaveRecord> inside;
    int32_t length = 0;
    if (index < CI::kPersonalSlots || depth >= CI::kMaxNestDepth || claimed.count(index) != 0 ||
        !CI::ReadStack(index, inside, kSlotCarried, length) || taken + inside.size() > W::kMaxNestedRecords) {
        ++emptied;
        UE_LOGW("player_inventory: a stored '%ls' comes back empty: its slot %d is not this player's to take",
                r.className.c_str(), index);
        return;
    }
    claimed.insert(index);
    g_converted.insert(index);
    taken += inside.size();
    r.nested = std::move(inside);
    for (auto& child : r.nested) Convert(child, depth + 1, claimed, taken, emptied);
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
            if (CI::IsContainerRecord(e.data)) CI::ClearInventoryIndex(e.data);
        }
}

}  // namespace

Stored BringUp(const std::string& guid, std::vector<uint8_t>& blob, int& emptied) {
    emptied = 0;
    coop::player_profile::Profile p;
    uint8_t version = 0;
    if (!W::Deserialize(blob, p, &version)) return Stored::Unreadable;
    if (version == W::kVersion) return Stored::Current;
    if (version == W::kVersionProjection) {
        LiftProjection(p);
    } else {
        // A half-loaded world has not listed its containers, and a slot one of them owns would read as free.
        std::unordered_set<int32_t> claimed;
        if (!coop::host_world_settle::Settled() || !Claimed(claimed)) return Stored::NotYet;
        size_t taken = 0;
        for (auto& r : p.items.inventory) Convert(r, 0, claimed, taken, emptied);
        for (auto& e : p.items.equipment) Convert(e.data, 0, claimed, taken, emptied);
        for (auto& e : p.items.hold) Convert(e.data, 0, claimed, taken, emptied);
    }
    std::vector<uint8_t> out = W::Serialize(p);
    if (out.size() > W::kMaxProfileBytes) return Stored::Unreadable;
    blob = std::move(out);
    if (emptied > 0) g_untold[guid] = emptied;
    return Stored::Converted;
}

uint8_t Untold(const std::string& guid) {
    const auto it = g_untold.find(guid);
    return it == g_untold.end() ? 0 : static_cast<uint8_t>((std::min)(it->second, 255));
}

void Told(const std::string& guid) { g_untold.erase(guid); }

void ForgetWorld(uint32_t) {
    g_converted.clear();
    g_untold.clear();
}

}  // namespace coop::player_profile_convert
