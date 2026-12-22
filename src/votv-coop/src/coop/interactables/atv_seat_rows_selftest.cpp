// coop/interactables/atv_seat_rows_selftest.cpp -- the un-gated truth table of atv_seat_table::PassengerRowsValid, run once
// per process (shape: coop/player/puppet_events_selftest.cpp). No honest host sends a table it could not hold, so no rig
// run reaches a refusal: each bad shape is asserted here from a stated input.

#include "coop/interactables/atv_seat_table.h"

#include "coop/player/slot_count.h"

#include "ue_wrap/core/log.h"

#include <cstdint>

namespace coop::atv_seat_table {
namespace {

bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("atv_seat_rows selftest FAIL: %s", what);
    };
    constexpr uint8_t kNone = 0xFF;
    constexpr uint8_t kCeiling = static_cast<uint8_t>(coop::players::kMaxPeers);
    auto valid = [](uint8_t a, uint8_t b, uint8_t c, uint8_t driver) {
        const uint8_t rows[kPassengerSeats] = {a, b, c};
        return PassengerRowsValid(rows, driver);
    };

    check(valid(kNone, kNone, kNone, kNone), "three free rows are taken");
    check(valid(0, 2, kNone, 1), "two riders beside a driver are taken");
    check(valid(kCeiling - 1, kNone, kNone, 0), "the last slot is taken");
    check(!valid(kCeiling, kNone, kNone, 0), "a slot at the ceiling is refused");
    check(!valid(2, kNone, 2, 0), "one slot in two seats is refused");
    check(!valid(kNone, 1, kNone, 1), "the driver in a passenger seat is refused");
    check(!valid(2, kCeiling, kNone, 0), "one bad row refuses the good one beside it");

    if (pass == total) {
        UE_LOGI("atv_seat_rows selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("atv_seat_rows selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

bool RunRowsSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

}  // namespace coop::atv_seat_table
