// coop/dev/atv_seat_drill_steps.cpp -- the step machinery of the ATV seat drill, run in lockstep by its peers; see
// atv_seat_drill_detail.h.
//
// A step is: the host's prep and its `go` mark; the acting peer's act and its `act` mark (what came of it, so the host knows what to
// wait for on the wire); the host's `done` mark, said when the step's act is done and its effect on the host's table has
// been seen or is known never to come; then every peer's decision. A client decides at the first host block it applies after it read
// `done` (a block carries the rows, and says so as a record), the host on its own table; a rejoined client at the first block of its
// life. A red that clears nothing still gets its block, since the host's idle ATV sends one every two seconds. A client that drives
// gets no such stream, so it decides on the block its row change brought (Since).

#include "atv_seat_drill_detail.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::atv_seat_drill::detail {

Rows MakeRows(uint8_t a, uint8_t b, uint8_t c) {
    Rows r;
    r.seat[0] = a;
    r.seat[1] = b;
    r.seat[2] = c;
    return r;
}

std::string RowsText(const Rows& r) {
    std::string s = "[";
    for (int i = 0; i < 3; ++i) {
        char buf[8];
        if (r.seat[i] == kFree) std::snprintf(buf, sizeof(buf), "-");
        else std::snprintf(buf, sizeof(buf), "%u", static_cast<unsigned>(r.seat[i]));
        s += buf;
        if (i < 2) s += ",";
    }
    return s + "]";
}

void Go(const std::string& id) { PS::Mark(Mk(id, "go").c_str()); }

bool AwaitGo(const std::string& id) {
    std::string t;
    return AwaitMark(Mk(id, "go"), t, kSignalS + kWalkS);
}

void ActDone(const std::string& id, const std::string& text) { PS::Mark(Mk(id, "act").c_str(), text.empty() ? "x" : text); }

bool AwaitAct(const std::string& id, std::string& text) { return AwaitMark(Mk(id, "act"), text, kSignalS + kWalkS); }

void Done(const std::string& id) { PS::Mark(Mk(id, "done").c_str()); }

bool NextRec(DE::Event e, uint32_t& cursor, const std::function<bool(const DE::Rec&)>& pred, DE::Rec& out) {
    DE::Rec r;
    while (DE::Next(e, cursor, r)) {
        if (!pred(r)) continue;
        out = r;
        return true;
    }
    return false;
}

Rows RowsOfRecord(int32_t packed) {
    return MakeRows(static_cast<uint8_t>(packed & 0xFF), static_cast<uint8_t>((packed >> 8) & 0xFF),
                    static_cast<uint8_t>((packed >> 16) & 0xFF));
}

namespace {

bool Same(const Rows& a, const Rows& b) {
    for (int i = 0; i < 3; ++i)
        if (a.seat[i] != b.seat[i]) return false;
    return true;
}

}  // namespace

void SayOk(const std::string& id) { PS::Mark(Mk(id, (std::string("ok_") + RoleName(MyRole())).c_str()).c_str()); }

bool Settle(const std::string& id, const std::string& step, const Rows& expect, const char* red, const Since* since) {
    std::string t;
    if (!AwaitMark(Mk(id, "done"), t, kRejoinS + kSignalS)) return false;
    Rows rows;
    if (MyRole() == kHost) {
        if (!ReadRows(rows)) {
            Invalid("the host's table does not hold the ATV");
            return false;
        }
    } else {
        // Without `since`, the block this peer decides on is the first it applies from here: the cursor is taken as the mark is read.
        uint32_t cur = since ? since->cursor : DE::Count(DE::kPassengerRows);
        const int32_t tag = Tag();
        DE::Rec r;
        if (!PollFn("the host block this step is decided on", kEventS, [&] {
                return NextRec(DE::kPassengerRows, cur,
                               [&](const DE::Rec& x) {
                                   return x.i0 == tag && !(since && since->changed && Same(RowsOfRecord(x.i1), since->before));
                               },
                               r)
                           ? 1
                           : 0;
            }))
            return false;
        if (r.i2 == 0) {
            Fail(step, red, "the host's block carried passenger rows that were refused as out of range");
            return false;
        }
        rows = RowsOfRecord(r.i1);
    }
    if (!Same(rows, expect)) {
        Fail(step, red, "the passenger rows are " + RowsText(rows) + ", expected " + RowsText(expect));
        return false;
    }
    std::string why;
    if (!PollFn("the bodies to settle", kEventS, [&]() -> int {
            const Bodies b = CheckBodies(rows, why);
            if (b == Bodies::Ok) return 1;
            if (b == Bodies::NotYet) return 0;
            Fail(step, red, why);
            return -1;
        }))
        return false;
    StepPass(step, "rows " + RowsText(rows) + " and every body as expected");
    SayOk(id);
    return true;
}

bool AwaitOks(const std::string& id) {
    std::string t;
    for (int r = 0; r < Peers(); ++r) {
        if (r == MyRole()) continue;
        if (!AwaitMark(Mk(id, (std::string("ok_") + RoleName(static_cast<Role>(r))).c_str()), t, kSignalS)) return false;
    }
    return true;
}

}  // namespace coop::dev::atv_seat_drill::detail
