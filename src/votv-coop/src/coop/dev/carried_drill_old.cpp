// coop/dev/carried_drill_old.cpp -- carried_drill=old: after the client leaves, the host seeds its store with a profile of
// the old form, whose two bags name a slot nobody claims and a standing chest's. Rejoined, the client's first bag holds
// its records, the second none, and the chest is untouched. See coop/dev/carried_drill.h.

#include "carried_drill_detail.h"

#include "coop/dev/drill_chat.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/save_record_wire.h"
#include "coop/player/player_profile_store.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::carried_drill::detail {
namespace {

namespace ci = ue_wrap::container_inventory;
namespace SR = ue_wrap::save_record;
namespace RV = coop::rig_verdict;
namespace DC = coop::dev::drill_chat;
namespace PS = coop::player_profile_store;
namespace W  = coop::save_record_wire;

constexpr const wchar_t* kUnclaimedBag = L"carried-old-unclaimed";
constexpr const wchar_t* kChestBag     = L"carried-old-chest";
constexpr const wchar_t* kSpareKey     = L"carried-old-spare";
constexpr const char* kAskChest = "CARRIED o1 ask chest";
constexpr const char* kChest    = "CARRIED o1 chest ";

bool     g_asked = false, g_answered = false;
uint64_t g_readMs = 0, g_askedMs = 0;

// A bag of the old form: `box`'s own record under `key`, naming the slot `index` and carrying nothing.
SR::SaveRecord OldBag(const SR::SaveRecord& box, const wchar_t* key, int32_t index) {
    SR::SaveRecord r = box;
    r.key = key;
    r.nested.clear();
    r.nestedCarried = false;
    ci::ClearInventoryIndex(r);
    r.ints[0][0] = index;
    return r;
}

const SR::SaveRecord* ByKey(const ue_wrap::inventory::PlayerInventory& inv, const wchar_t* key) {
    for (const auto& r : inv.inventory)
        if (r.key == key) return &r;
    return nullptr;
}

// What the bag under `key` names and holds now; false when the record or its slot does not read.
bool Slot(const ue_wrap::inventory::PlayerInventory& inv, const wchar_t* key, int32_t& index, std::vector<SR::SaveRecord>& recs) {
    const SR::SaveRecord* r = ByKey(inv, key);
    int32_t length = -1;
    return r && ci::ContainerStackIndex(*r, index) && ci::ReadStack(index, recs, kMaxRecords, length);
}

}  // namespace

bool OldSeed(const std::string& guid, void* chest) {
    std::vector<uint8_t> blob;
    coop::player_profile::Profile p;
    if (PS::Get(guid, blob) != PS::Found::Yes || !coop::inventory_wire::Deserialize(blob, p)) {
        Invalid("the guest's stored profile did not read");
        return false;
    }
    const SR::SaveRecord* box = nullptr;
    for (const auto& r : p.items.inventory)
        if (r.className == kBoxClass) box = &r;
    if (!box || !box->nestedCarried || !Holds(box->nested, kPocketFill)) {
        Invalid("the guest's stored profile holds no gem box with its records");
        return false;
    }
    SR::SaveRecord spare = *box;
    spare.key = kSpareKey;
    int32_t unclaimed = -1, chestIndex = -1;
    if (!ci::PlaceNested(ue_wrap::inventory::ResolveSaveSlot(), spare, SR::ClassLoad::Immediate) ||
        !ci::ContainerStackIndex(spare, unclaimed)) {
        Invalid("the slot nobody claims could not be made");
        return false;
    }
    void* chestInv = ci::InventoryOf(chest);
    if (!chestInv || !ci::StackIndexOf(chestInv, chestIndex) || chestIndex < ci::kPersonalSlots) {
        Invalid("the chest names no slot of its own");
        return false;
    }
    std::vector<uint8_t> old{coop::inventory_wire::kVersionIndexed};
    W::AppU32(old, 2);
    W::SerSave(old, OldBag(*box, kUnclaimedBag, unclaimed));
    W::SerSave(old, OldBag(*box, kChestBag, chestIndex));
    W::AppU32(old, 0);   // equipment
    W::AppU32(old, 0);   // hold
    coop::inventory_wire::AppendState(old, nullptr, coop::player_profile::Pose{});
    const PS::PutOutcome put = PS::Put(guid, std::move(old), std::string());
    if (put != PS::PutOutcome::Stored) {
        Invalid("the store did not take the old profile");
        return false;
    }
    UE_LOGI("[CARRIED-DRILL] host: the guest's profile is seeded in the old form: one bag names slot %d, which nobody claims "
            "(%d records), one the chest's slot %d", unclaimed, kPocketFill.count, chestIndex);
    return true;
}

void OldHostTick(void* chest) {
    if (g_answered || !DC::SeenHas(kAskChest)) return;
    g_answered = true;
    std::vector<SR::SaveRecord> recs;
    void* inv = chest ? ci::InventoryOf(chest) : nullptr;
    const bool held = inv && ci::ReadContents(inv, recs, kMaxRecords) && Holds(recs, kChestFill);
    DC::Say(kChest + std::to_string(held ? 1 : 0));
}

void OldClientTick() {
    if (g_asked) {
        std::string rest;
        if (!DC::SeenRestOf(kChest, &rest)) {
            if (::GetTickCount64() - g_askedMs > kStepBoundMs) End(RV::Outcome::Invalid, "the host never said what the chest holds");
            return;
        }
        if (std::atoi(rest.c_str()) != 1) {
            End(RV::Outcome::Fail, "the chest the old bag named no longer holds its %d records", kChestFill.count);
            return;
        }
        End(RV::Outcome::Pass, "the bag that named a slot nobody claims holds its records, the one that named the chest's is "
                               "empty, the chest holds its own");
        return;
    }
    ue_wrap::inventory::PlayerInventory now;
    if (!ue_wrap::inventory::ReadAll(now)) {
        if (!g_readMs) g_readMs = ::GetTickCount64();
        if (::GetTickCount64() - g_readMs > kStepBoundMs) End(RV::Outcome::Invalid, "the rejoined client's inventory never read");
        return;
    }
    int32_t a = -1, b = -1;
    std::vector<SR::SaveRecord> first, second;
    if (!Slot(now, kUnclaimedBag, a, first) || !Slot(now, kChestBag, b, second)) {
        End(RV::Outcome::Fail, "an old bag is gone or names no slot (first %d, second %d)", a, b);
        return;
    }
    UE_LOGI("[CARRIED-DRILL] client life 2: the first old bag names slot %d and holds %s; the second names slot %d and holds %s",
            a, ClassList(first).c_str(), b, ClassList(second).c_str());
    if (!Holds(first, kPocketFill) || !second.empty() || a < ci::kPersonalSlots || b < ci::kPersonalSlots || a == b) {
        End(RV::Outcome::Fail, "the first old bag holds %s (want %dx %ls), the second %s (want nothing)",
            ClassList(first).c_str(), kPocketFill.count, kPocketFill.cls, ClassList(second).c_str());
        return;
    }
    DC::SeenHas(kChest);   // the history records from the first read on: before the host's answer
    DC::Say(kAskChest);
    g_asked = true;
    g_askedMs = ::GetTickCount64();
}

void OldReset() { g_asked = g_answered = false; g_readMs = g_askedMs = 0; }

}  // namespace coop::dev::carried_drill::detail
