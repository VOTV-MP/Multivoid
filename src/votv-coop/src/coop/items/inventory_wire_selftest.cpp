// coop/items/inventory_wire_selftest.cpp -- the profile codec's rows (coop/items/inventory_wire.h), on stated blobs, and
// the host's wait on a profile it cannot read (coop/items/inventory_wait.h).

#include "coop/items/inventory_wire.h"

#include "coop/items/inventory_wait.h"  // the host's bound on a joiner's wait
#include "player_profile_convert.h"  // FitBytes
#include "coop/items/item_contents.h"  // AmendRoundTrips, the parse the profile store's amender stands on
#include "coop/items/save_record_wire.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace coop::inventory_wire {
namespace {

namespace W = coop::save_record_wire;

using coop::player_profile::Pose;
using coop::player_profile::Profile;
using ue_wrap::save_record::SaveRecord;

int g_checks = 0;
int g_fails = 0;

void Check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fails;
    UE_LOGE("inventory_wire[selftest]: FAIL: %s", what);
}

SaveRecord Bag(std::vector<SaveRecord> inside) {
    SaveRecord r;
    r.className = L"prop_container_C";
    r.ints = {{-1}};
    r.nested = std::move(inside);
    r.nestedCarried = true;
    return r;
}

size_t Walked(const Profile& p) {
    size_t n = 0;
    coop::player_profile::ForEachRecord(p, [&n](const SaveRecord&) { ++n; });
    return n;
}

// A bag holding one record of `bytes` bytes.
SaveRecord HeavyBag(size_t bytes) {
    SaveRecord inside;
    inside.bytes = {std::vector<uint8_t>(bytes)};
    return Bag({inside});
}

// The fourth bag of a chain at the depth limit: carried as empty when it holds nothing, not carried when it holds a record.
void DepthRow() {
    Profile back;
    Profile empty;
    empty.items.inventory.push_back(Bag({Bag({Bag({Bag({})})})}));
    Check(Deserialize(Serialize(empty), back) && back.items.inventory[0].nested[0].nested[0].nested[0].nestedCarried &&
              back.items.inventory[0].nested[0].nested[0].nested[0].nested.empty(),
          "an empty bag at the depth limit did not cross as carried with none");
    Profile full;
    full.items.inventory.push_back(Bag({Bag({Bag({Bag({SaveRecord{}})})})}));
    Check(Deserialize(Serialize(full), back) && !back.items.inventory[0].nested[0].nested[0].nested[0].nestedCarried,
          "a bag at the depth limit that holds a record was written as carried");
}

// A profile past its bound loses its largest bag, whose slot is given back, and nothing else.
void FitRow() {
    namespace PC = coop::player_profile_convert;
    Profile p;
    p.items.inventory.push_back(HeavyBag(700 * 1024));
    p.items.inventory.push_back(HeavyBag(500 * 1024));
    p.items.inventory.push_back(SaveRecord{});
    PC::Taken taken{{&p.items.inventory[0], 7}, {&p.items.inventory[1], 8}};
    std::vector<PC::Lost> lost;
    Check(PC::FitBytes(p, 1000 * 1000, taken, lost) && lost.size() == 1 && p.items.inventory.size() == 3 &&
              p.items.inventory[0].nested.empty() && p.items.inventory[0].nestedCarried &&
              p.items.inventory[1].nested.size() == 1 && taken.size() == 1 && taken.count(&p.items.inventory[1]) == 1,
          "the largest bag alone comes back empty past the bound");
    Check(!PC::FitBytes(p, 16, taken, lost) && lost.size() == 2 && taken.empty(),
          "a profile past the bound with every bag empty was said to fit");
}

// A version 4 blob of one inventory record whose bags go `levels` deep, written byte by byte: the writer itself never
// writes past the depth.
std::vector<uint8_t> Chain(int levels) {
    std::vector<uint8_t> b;
    W::AppU8(b, kVersion);
    W::AppU32(b, 1);
    for (int i = 0; i < levels; ++i) {
        W::SerSave(b, SaveRecord{});
        W::AppU8(b, 1);
        W::AppU32(b, 1);
    }
    W::SerSave(b, SaveRecord{});
    W::AppU8(b, 0);
    W::AppU32(b, 0);
    W::AppU32(b, 0);
    AppendState(b, nullptr, Pose{});
    return b;
}

// A profile a newer build wrote is told apart by its version byte, before anything of it is read or kept.
void NewerRow() {
    namespace PC = coop::player_profile_convert;
    std::vector<uint8_t> newer = Serialize(Profile{});
    newer.front() = static_cast<uint8_t>(kVersion + 1);
    const std::vector<uint8_t> was = newer;
    int emptied = -1;
    Check(PC::BringUp(std::string(32, 'a'), newer, emptied) == PC::Stored::Newer && newer == was && emptied == 0,
          "a profile of a newer version");
}

// The host's wait on a profile that cannot be read, on a stated clock.
void WaitRow() {
    using std::chrono::seconds;
    coop::inventory_wait::OpenWait open;
    const coop::inventory_wait::OpenWait::Clock::time_point t0{std::chrono::hours(1)};
    const bool early = open.Over(t0) || open.Over(t0 + seconds(9));
    Check(!early && open.Started() && open.Over(t0 + seconds(10)), "the host's bound on an unreadable profile");
    open.Clear();
    Check(!open.Started() && !open.Over(t0 + seconds(20)), "a wait started afresh counts from nothing");
}

void Run() {
    Profile p;
    p.items.inventory.push_back(Bag({Bag({Bag({SaveRecord{}})})}));
    p.items.equipment.emplace_back();
    p.items.hold.emplace_back();
    p.items.hold.back().data = Bag({SaveRecord{}, SaveRecord{}});
    const std::vector<uint8_t> blob = Serialize(p);
    Profile back;
    Check(Deserialize(blob, back) && Serialize(back) == blob, "a round trip three deep");
    Check(NestedCount(back.items) == 5 && Walked(back) == 8, "the count of carried records and the walk over all");
    Check(coop::item_contents::dev::AmendRoundTrips(blob, nullptr), "the amender's parse of a version 4");
    Check(Deserialize(Chain(W::kMaxNestDepth), back), "three carried levels");
    Check(!Deserialize(Chain(W::kMaxNestDepth + 1), back), "a fourth carried level was taken");

    // The record bound, over two bags together.
    Profile many;
    many.items.inventory.push_back(Bag(std::vector<SaveRecord>(kMaxNestedRecords / 2)));
    many.items.inventory.push_back(Bag(std::vector<SaveRecord>(kMaxNestedRecords / 2)));
    Check(Deserialize(Serialize(many), back), "the record bound itself");
    many.items.inventory.back().nested.emplace_back();
    Check(!Deserialize(Serialize(many), back), "one record past the bound was taken");

    std::vector<uint8_t> indexed;
    W::AppU8(indexed, kVersionIndexed);
    W::AppU32(indexed, 1);
    SaveRecord flat;
    flat.ints = {{5}};
    W::SerSave(indexed, flat);
    W::AppU32(indexed, 0);
    W::AppU32(indexed, 0);
    AppendState(indexed, nullptr, Pose{});
    uint8_t ver = 0;
    Check(!Deserialize(indexed, back), "a version 3 was read unasked");
    Check(Deserialize(indexed, back, &ver) && ver == kVersionIndexed && back.items.inventory.size() == 1 &&
              !back.items.inventory[0].nestedCarried && back.items.inventory[0].ints == flat.ints,
          "a version 3 asked for");
    Check(!coop::item_contents::dev::AmendRoundTrips(indexed, nullptr), "the amender's parse took a version 3");

    std::vector<uint8_t> projection;
    W::AppU8(projection, kVersionProjection);
    for (int i = 0; i < 3; ++i) W::AppU32(projection, 0);
    Check(!Deserialize(projection, back), "a version 1 was read unasked");
    Check(Deserialize(projection, back, &ver) && ver == kVersionProjection, "a version 1 asked for");
    DepthRow();
    FitRow();
    NewerRow();
    WaitRow();
}

}  // namespace

void RunSelftest() {
    static bool s_done = false;
    if (s_done) return;
    s_done = true;
    Run();
    if (g_fails == 0)
        UE_LOGI("inventory_wire[selftest]: ALL PASS (%d checks)", g_checks);
    else
        UE_LOGE("inventory_wire[selftest]: %d of %d checks FAILED", g_fails, g_checks);
}

}  // namespace coop::inventory_wire
