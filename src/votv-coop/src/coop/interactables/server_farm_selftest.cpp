// coop/interactables/server_farm_selftest.cpp -- the un-gated selftest of the server farm's pure rules, run once per
// process (shape: coop/interactables/atv_seat_rows_selftest.cpp). No honest world holds a box without a key or two of
// one key, so no rig run reaches these: each is asserted here from a stated input.

#include "coop/interactables/server_farm.h"

#include "ue_wrap/core/log.h"

namespace coop::server_farm {
namespace {

bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("server_farm selftest FAIL: %s", what);
    };

    check(IdOfKey(L"DishServer_aB3") == IdOfKey(L"DISHSERVER_Ab3") && IdOfKey(L"dishserver_ab3") != 0,
          "two casings of one key are one id");
    check(IdOfKey(L"dishserver_ab3") != IdOfKey(L"dishserver_ab4"), "two keys are two ids");
    check(IdOfKey(L"None") == 0 && IdOfKey(L"NONE") == 0, "a box keyed None has no id");
    check(IdOfKey(L"") == 0, "an empty key has no id");

    int a = 0, b = 0, c = 0, d = 0;  // stand-ins for four boxes: compared, never read
    std::vector<Box> boxes = {{&a, 7}, {&b, 9}, {&c, 7}, {&d, 0}};
    std::set<uint32_t> said;
    const std::vector<uint32_t> first = KeepNamed(boxes, said);
    check(boxes.size() == 1 && boxes[0].box == &b && boxes[0].id == 9, "a doubled id names neither box, nor does no id");
    check(first.size() == 1 && first[0] == 7, "a doubled id is said");
    boxes = {{&a, 7}, {&c, 7}};
    check(KeepNamed(boxes, said).empty() && boxes.empty(), "a doubled id is said once, and its boxes stay unnamed");

    struct Entry { uint32_t id; int value; };
    const Entry page[] = {{7, 1}, {8, 2}, {9, 3}};
    check(PageWellFormed(page, 3, 3), "a full page is taken");
    check(!PageWellFormed(page, 3, 2), "a page past its cap is refused");
    const Entry twice[] = {{7, 1}, {8, 2}, {7, 3}};
    check(!PageWellFormed(twice, 3, 3), "a page naming an id twice is refused");
    const std::vector<Box> here = {{&a, 7}, {&b, 9}};  // the box of id 8 is not here
    int got = 0;
    const int skipped = ApplyByName(here, page, 3, [&](void* box, const Entry& e) {
        got += box == &a ? e.value * 10 : box == &b ? e.value * 100 : 1000;
    });
    check(skipped == 1 && got == 310, "an unknown id is skipped and the rest of the page applies");

    if (pass == total) {
        UE_LOGI("server_farm selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("server_farm selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::server_farm
