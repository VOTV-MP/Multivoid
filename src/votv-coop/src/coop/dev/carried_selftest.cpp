// coop/dev/carried_selftest.cpp -- see coop/dev/carried_selftest.h.

#include "coop/dev/carried_selftest.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/log.h"

#include <utility>

namespace coop::dev::carried_selftest {
namespace {

namespace CI = ue_wrap::container_inventory;
namespace SR = ue_wrap::save_record;

int g_checks = 0;
int g_fails = 0;

void Check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fails;
    UE_LOGE("carried[selftest]: FAIL: %s", what);
}

// A record of the container base class naming GObjStack[index].
SR::SaveRecord Bag(int32_t index) {
    SR::SaveRecord r;
    r.className = L"prop_container_C";
    r.ints = {{index}};
    return r;
}

// `bag` given a slot in `save` holding what it carries; the slot, or -1.
int32_t Place(void* save, SR::SaveRecord bag, const wchar_t* key) {
    bag.key = key;
    bag.nestedCarried = true;
    if (!CI::PlaceNested(save, bag, SR::ClassLoad::Immediate)) return -1;
    return bag.ints.empty() || bag.ints[0].empty() ? -1 : bag.ints[0][0];
}

// Four bags, each in the one before, so the fourth lies kMaxNestDepth deep, with a record in it when `filled`.
SR::SaveRecord Chain(bool filled) {
    SR::SaveRecord chain = Bag(-1);
    chain.nestedCarried = true;
    if (filled) chain.nested.emplace_back();
    for (int i = 0; i < CI::kMaxNestDepth; ++i) {
        SR::SaveRecord outer = Bag(-1);
        outer.nestedCarried = true;
        outer.nested.push_back(std::move(chain));
        chain = std::move(outer);
    }
    return chain;
}

void Run(void* save) {
    const int32_t empty = Place(save, Bag(-1), L"carried-selftest-empty");
    Check(empty >= CI::kPersonalSlots, "an empty bag was given no slot past the players' own");

    SR::SaveRecord read = Bag(empty);
    Check(CI::AttachNested(read) == CI::NestRead::Whole && read.nestedCarried && read.nested.empty() &&
              !CI::CarriesInventoryIndex(read),
          "an empty slot was not carried with 0 records and its index cleared");
    const int32_t again = Place(save, std::move(read), L"carried-selftest-again");
    Check(again >= CI::kPersonalSlots && again != empty, "a carried empty bag got no slot of its own");

    SR::SaveRecord full = Bag(-1);
    full.nested.resize(513);
    const int32_t big = Place(save, std::move(full), L"carried-selftest-513");
    SR::SaveRecord tooMany = Bag(big);
    int32_t count = 0;
    Check(CI::ReadStackCount(big, count) && count == 513 && CI::AttachNested(tooMany) == CI::NestRead::TooMany &&
              !tooMany.nestedCarried && !CI::CarriesInventoryIndex(tooMany),
          "a slot of 513 records was not left behind and named");

    SR::SaveRecord personal = Bag(0);
    Check(CI::AttachNested(personal) == CI::NestRead::Whole && !personal.nestedCarried &&
              !CI::CarriesInventoryIndex(personal),
          "slot 0 was carried");
    SR::SaveRecord never = Bag(0);
    never.ints.clear();
    Check(CI::AttachNested(never) == CI::NestRead::Whole && !never.nestedCarried && !CI::CarriesInventoryIndex(never),
          "a bag never set up was carried");

    SR::SaveRecord deep = Bag(Place(save, Chain(true), L"carried-selftest-deep"));
    Check(CI::AttachNested(deep) == CI::NestRead::TooDeep, "a bag three deep with a record was not named as too deep");
    SR::SaveRecord bare = Bag(Place(save, Chain(false), L"carried-selftest-deep-empty"));
    Check(CI::AttachNested(bare) == CI::NestRead::Whole && bare.nested.size() == 1 && bare.nested[0].nested.size() == 1 &&
              bare.nested[0].nested[0].nested.size() == 1 && bare.nested[0].nested[0].nested[0].nestedCarried &&
              bare.nested[0].nested[0].nested[0].nested.empty(),
          "an empty bag three deep was not carried with none");
}

}  // namespace

void Tick(coop::net::Session* s) {
    static const bool s_on = coop::config::ResolveFlag(coop::config_registry::rows::inventory_selftest);
    static bool s_done = false;
    if (!s_on || s_done || !s || !s->running()) return;
    const bool settled = s->role() == coop::net::Role::Host ? coop::host_world_settle::Settled()
                                                            : coop::net_pump::IsWorldSettled();
    if (!settled) return;
    void* const save = ue_wrap::inventory::ResolveSaveSlot();
    if (!save || !CI::IsContainerRecord(Bag(-1))) return;
    s_done = true;
    Run(save);
    if (g_fails == 0)
        UE_LOGI("carried[selftest]: ALL PASS (%d checks)", g_checks);
    else
        UE_LOGE("carried[selftest]: %d of %d checks FAILED", g_fails, g_checks);
}

}  // namespace coop::dev::carried_selftest
