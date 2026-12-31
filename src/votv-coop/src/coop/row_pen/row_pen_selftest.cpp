// coop/row_pen/row_pen_selftest.cpp -- the un-gated selftest of coop/row_pen/row_pen.h, run once a process from the
// first session start: no drill fills a pen or meets its bounds, so its order, bounds and holds are proved here on
// pinned lines, with the time passed in.

#include "coop/row_pen/row_pen.h"

#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::row_pen {
namespace {

using Bytes = std::vector<uint8_t>;
using std::chrono::milliseconds;
using std::chrono::seconds;

constexpr const char* kName = "row_pen_selftest";

struct Checker {
    int pass = 0, total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "row_pen selftest FAIL: %s", what);
    }
};

// A line as a replay or a visit met it; `tag` is its blob's first byte, 0 for an empty one.
struct Met {
    Kind     kind;
    uint8_t  tag;
    uint64_t hash;
    uint8_t  senderSlot;
    size_t   bytes;
};

// The pen's callbacks are plain functions, so what a replay records and how it answers stand here.
std::vector<Met> g_met;
uint64_t g_refuseHash = 0;     // the replay of this row answers false; 0 refuses none
RowPen* g_clearIn = nullptr;   // the replay clears this pen, then answers false

void Note(std::vector<Met>& into, Kind kind, const Bytes& blob, uint64_t hash, uint8_t senderSlot) {
    into.push_back({kind, blob.empty() ? uint8_t{0} : blob.front(), hash, senderSlot, blob.size()});
}

bool Replay(Kind kind, const Bytes& blob, uint64_t hash, uint8_t senderSlot) {
    Note(g_met, kind, blob, hash, senderSlot);
    if (g_clearIn) {
        g_clearIn->Clear();
        return false;
    }
    return g_refuseHash == 0 || hash != g_refuseHash;
}

void Visit(void* ctx, Kind kind, const Bytes& blob, uint64_t hash, uint8_t senderSlot) {
    Note(*static_cast<std::vector<Met>*>(ctx), kind, blob, hash, senderSlot);
}

bool ApplyRowTwo(uint64_t hash) { return hash == 2; }

bool Is(const Met& m, Kind kind, uint8_t tag, uint64_t hash, uint8_t senderSlot) {
    return m.kind == kind && m.tag == tag && m.hash == hash && m.senderSlot == senderSlot;
}

bool ParkTag(RowPen& pen, Kind kind, uint8_t tag, uint64_t hash, uint8_t senderSlot) {
    return pen.Park(kind, Bytes{tag}, hash, senderSlot);
}

// The rows 1..`n` parked as appends from slot 1; whether every one was taken.
bool Appends(RowPen& pen, uint64_t n) {
    bool all = true;
    for (uint64_t h = 1; h <= n; ++h) all = ParkTag(pen, Kind::Append, 1, h, 1) && all;
    return all;
}

// Whether the replays met exactly the rows `first`..`last`, in that order.
bool MetRows(uint64_t first, uint64_t last) {
    if (g_met.size() != last - first + 1) return false;
    for (size_t i = 0; i < g_met.size(); ++i)
        if (g_met[i].hash != first + i) return false;
    return true;
}

void TestOrderKept(Checker& check) {
    RowPen pen{kName};
    ParkTag(pen, Kind::Append, 1, 11, 1);
    pen.Park(Kind::Delete, Bytes{}, 12, 2);
    ParkTag(pen, Kind::Append, 3, 13, 1);
    pen.Park(Kind::Delete, Bytes{}, 11, 1);
    check(pen.Parked() == 4, "four lines wait");
    check(pen.ParkedAppend(11) && pen.ParkedAppend(13) && !pen.ParkedAppend(12),
          "a waiting append is found by its row, a waiting delete is not one");
    std::vector<Met> seen;
    pen.ForEachParked(2, &Visit, &seen);
    check(seen.size() == 2 && Is(seen[0], Kind::Append, 1, 11, 1) && Is(seen[1], Kind::Delete, 0, 12, 2),
          "a visit of the first two meets them in order");
    check(pen.Parked() == 4, "a visit takes nothing out");
    g_met.clear();
    check(pen.Drain(&Replay, 16) == 4 && pen.Parked() == 0, "a drain replays all four");
    check(g_met.size() == 4 && Is(g_met[0], Kind::Append, 1, 11, 1) && Is(g_met[1], Kind::Delete, 0, 12, 2) &&
              Is(g_met[2], Kind::Append, 3, 13, 1) && Is(g_met[3], Kind::Delete, 0, 11, 1),
          "appends and deletes come out in the order they went in");
    check(!pen.ParkedAppend(11), "a replayed append waits no more");
}

void TestOrderLines(Checker& check) {
    RowPen pen{kName};
    ParkTag(pen, Kind::Order, 1, 0, 0);
    check(ParkTag(pen, Kind::Order, 2, 0, 0) && pen.Parked() == 1, "an order behind the same slot's replaces it");
    ParkTag(pen, Kind::Order, 3, 0, 1);
    check(pen.Parked() == 2, "an order behind another slot's does not");
    ParkTag(pen, Kind::Order, 4, 0, 0);
    check(pen.Parked() == 3, "nor one with another slot's between it and its own");
    ParkTag(pen, Kind::Append, 5, 15, 0);
    ParkTag(pen, Kind::Order, 6, 0, 0);
    check(pen.Parked() == 5, "nor one behind an append of the same slot");
    g_met.clear();
    pen.Drain(&Replay, 16);
    check(g_met.size() == 5 && g_met[0].tag == 2 && g_met[1].tag == 3 && g_met[2].tag == 4 && g_met[3].tag == 5 &&
              g_met[4].tag == 6,
          "the replacing order stands where the replaced one stood");
}

void TestLineBound(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName};
    check(Appends(pen, 255) && ParkTag(pen, Kind::Order, 1, 0, 0), "256 lines are taken");
    check(!ParkTag(pen, Kind::Append, 1, 257, 1) && pen.Parked() == 256, "the 257th is refused");
    check(held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("row_pen_selftest: a line from slot 1 REFUSED"),
          "the first refusal is said under the lane's name");
    check(!ParkTag(pen, Kind::Order, 2, 0, 1) && held.Count(ue_wrap::log::Level::Warn) == 1,
          "the next refusal of the episode is not said");
    check(ParkTag(pen, Kind::Order, 3, 0, 0) && pen.Parked() == 256, "a full pen still takes a replacing order");
    g_met.clear();
    check(pen.Drain(&Replay, 1000) == 256 && g_met.size() == 256, "all 256 drain");
    check(g_met.front().hash == 1 && g_met[254].hash == 255 && g_met.back().tag == 3,
          "they are the first 256, in order");
    check(held.Count(ue_wrap::log::Level::Warn) == 2 && held.Holds("2 line(s) were refused"),
          "the count is said when the episode ends");
}

void TestByteBound(Checker& check) {
    constexpr size_t kCap = size_t{2} << 20;
    RowPen pen{kName};
    check(pen.Park(Kind::Append, Bytes(kCap / 2), 1, 1) && pen.Park(Kind::Append, Bytes(kCap / 2 - 1), 2, 1) &&
              pen.Park(Kind::Order, Bytes(1, 1), 0, 0),
          "lines up to 2 MB exactly are taken");
    check(!pen.Park(Kind::Append, Bytes(1), 3, 1) && pen.Parked() == 3, "one byte more is refused");
    check(!pen.Park(Kind::Order, Bytes(2, 2), 0, 0), "a replacing order past the bound is refused");
    std::vector<Met> seen;
    pen.ForEachParked(3, &Visit, &seen);
    check(seen.size() == 3 && seen[2].tag == 1 && seen[2].bytes == 1, "and the order it would replace stays");
    check(pen.Park(Kind::Order, Bytes(1, 3), 0, 0), "a replacing order inside the bound is taken");
    check(pen.Park(Kind::Delete, Bytes{}, 4, 1) && pen.Parked() == 4, "a delete carries no bytes and is taken");
    g_met.clear();
    pen.Drain(&Replay, 16);
    check(pen.Park(Kind::Append, Bytes(kCap), 5, 1), "a drained pen has all its bytes again");
    pen.Clear();
    check(!pen.Park(Kind::Append, Bytes(kCap + 1), 6, 1) && pen.Park(Kind::Append, Bytes(kCap), 7, 1),
          "one line past 2 MB is refused and a cleared pen has all its bytes again");
}

void TestPutBack(Checker& check) {
    constexpr size_t kCap = size_t{2} << 20;
    RowPen pen{kName};
    pen.Park(Kind::Append, Bytes(1, 1), 1, 1);
    pen.Park(Kind::Append, Bytes(kCap - 2, 2), 2, 1);
    pen.Park(Kind::Append, Bytes(1, 3), 3, 1);
    g_met.clear();
    g_refuseHash = 2;
    check(pen.Drain(&Replay, 16) == 1 && pen.Parked() == 2 && MetRows(1, 2), "a refused replay ends the drain");
    check(!pen.Park(Kind::Append, Bytes(2), 4, 1) && pen.Park(Kind::Append, Bytes(1), 4, 1),
          "the line put back counts its bytes again");
    g_met.clear();
    g_refuseHash = 0;
    check(pen.Drain(&Replay, 16) == 3 && MetRows(2, 4), "the refused line is at the head");
}

void TestBudget(Checker& check) {
    RowPen pen{kName};
    Appends(pen, 5);
    g_met.clear();
    check(pen.Drain(&Replay, 2) == 2 && pen.Parked() == 3 && MetRows(1, 2), "a drain stops at its budget");
    check(pen.Drain(&Replay, 0) == 0 && pen.Parked() == 3, "a budget of zero replays nothing");
    g_met.clear();
    check(pen.Drain(&Replay, 16) == 3 && pen.Parked() == 0 && MetRows(3, 5), "the rest follow in order");
}

void TestClear(Checker& check) {
    RowPen pen{kName};
    Appends(pen, 3);
    pen.HoldDelete(9, 1, Clock::time_point{});
    g_met.clear();
    g_clearIn = &pen;
    const size_t replayed = pen.Drain(&Replay, 16);
    g_clearIn = nullptr;
    check(replayed == 0 && MetRows(1, 1), "a Clear inside a replay ends the drain");
    check(pen.Parked() == 0 && pen.HeldDeletes() == 0, "and nothing is put back");
    Appends(pen, 2);
    pen.HoldDelete(9, 1, Clock::time_point{});
    check(pen.Clear() == 2 && pen.Parked() == 0 && pen.HeldDeletes() == 0,
          "a Clear drops both kinds and answers the parked lines dropped");
}

void TestHeldPairs(Checker& check) {
    RowPen pen{kName};
    const Clock::time_point t0{};
    check(pen.HoldDelete(7, 1, t0) && pen.HoldDelete(7, 2, t0) && pen.HeldDeletes() == 2,
          "two deletes of one row are held");
    check(!pen.ConsumeDelete(8), "an append of another row meets none");
    check(pen.ConsumeDelete(7) && pen.HeldDeletes() == 1, "the first append meets one");
    check(pen.ConsumeDelete(7) && pen.HeldDeletes() == 0, "the second meets the other");
    check(!pen.ConsumeDelete(7), "a third meets none");
}

void TestHeldBound(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName};
    const Clock::time_point t0{};
    bool all = true;
    for (uint64_t h = 1; h <= 256; ++h) all = pen.HoldDelete(h, 1, t0) && all;
    check(all && pen.HeldDeletes() == 256, "256 deletes are held");
    check(!pen.HoldDelete(257, 1, t0) && !pen.HoldDelete(258, 1, t0) && pen.HeldDeletes() == 256,
          "the 257th and the next are refused");
    check(held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("row_pen_selftest: tombstone REFUSED"),
          "the first refusal alone is said, under the lane's name");
    check(pen.ConsumeDelete(1) && !pen.ConsumeDelete(257), "the first 256 are the ones held");
    check(pen.HoldDelete(259, 1, t0), "a freed place is taken again");
    check(held.Count(ue_wrap::log::Level::Warn) == 2 && held.Holds("2 unmatched delete(s) were refused"),
          "and the count is said then");
}

void TestHoldTime(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName};
    const Clock::time_point t0{};
    pen.HoldDelete(1, 1, t0);
    pen.HoldDelete(2, 1, t0 + seconds(5));
    pen.ExpireDeletes(t0 + seconds(20) - milliseconds(1));
    check(pen.HeldDeletes() == 2, "a hold lasts to its last millisecond");
    pen.ExpireDeletes(t0 + seconds(20));
    check(pen.HeldDeletes() == 1 && !pen.ConsumeDelete(1), "at 20 s the older one goes, the younger stays");
    check(held.Count(ue_wrap::log::Level::Warn) == 1 && held.Holds("expired unmatched"), "an expiry is said");
    pen.RestampDeletes(t0 + seconds(24));
    pen.ExpireDeletes(t0 + seconds(44) - milliseconds(1));
    check(pen.HeldDeletes() == 1, "a restamped delete has a full hold from then");
    pen.ExpireDeletes(t0 + seconds(44));
    check(pen.HeldDeletes() == 0, "and goes at its end");
    pen.HoldDelete(1, 1, t0);
    pen.HoldDelete(2, 1, t0);
    pen.HoldDelete(3, 1, t0);
    pen.RetryDeletes(&ApplyRowTwo);
    check(pen.HeldDeletes() == 2 && !pen.ConsumeDelete(2), "a retry retires the delete that applied");
    check(pen.ConsumeDelete(1) && pen.ConsumeDelete(3), "and keeps the others");
}

bool Body() {
    Checker check;
    {
        // The refusals and expiries are made on purpose: their WARN lines are held, not written as the run's.
        ue_wrap::log::Capture held;
        TestOrderKept(check);
        TestOrderLines(check);
        TestLineBound(check, held);
        TestByteBound(check);
        TestPutBack(check);
        TestBudget(check);
        TestClear(check);
        TestHeldPairs(check);
        TestHeldBound(check, held);
        TestHoldTime(check, held);
    }
    g_met = {};
    if (check.pass == check.total) {
        UE_LOGI("row_pen selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("row_pen selftest: %d/%d checks passed", check.pass, check.total);
    return false;
}

}  // namespace

bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = Body(); });
    return verdict;
}

}  // namespace coop::row_pen
