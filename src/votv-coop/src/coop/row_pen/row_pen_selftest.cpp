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
using ue_wrap::log::Level;

constexpr const char* kName = "row_pen_selftest";
const char* Why() { return "the selftest holds them"; }

Author HostAuthor() { return {0, 1, false}; }
Author Guest(uint8_t slot, uint8_t occupant = 1) { return {slot, occupant, true}; }

struct Checker {
    int pass = 0, total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        ue_wrap::log::WriteUncaptured(Level::Error, "row_pen selftest FAIL: %s", what);
    }
};

// A line as a replay or a visit met it; `tag` is its blob's first byte, 0 for an empty one.
struct Met {
    Kind     kind;
    uint8_t  tag;
    uint64_t hash;
    Author   author;
    size_t   bytes;
};

// The pen's callbacks are plain functions, so what a replay records and how it answers stand here.
std::vector<Met> g_met;
uint64_t g_refuseHash = 0;     // the replay of this row answers false; 0 refuses none
RowPen* g_clearIn = nullptr;   // the replay clears this pen, then answers false

void Note(std::vector<Met>& into, Kind kind, const Bytes& blob, uint64_t hash, const Author& author) {
    into.push_back({kind, blob.empty() ? uint8_t{0} : blob.front(), hash, author, blob.size()});
}

bool Replay(Kind kind, const Bytes& blob, uint64_t hash, const Author& author) {
    Note(g_met, kind, blob, hash, author);
    if (g_clearIn) {
        g_clearIn->Clear();
        return false;
    }
    return g_refuseHash == 0 || hash != g_refuseHash;
}

void Visit(void* ctx, Kind kind, const Bytes& blob, uint64_t hash, const Author& author) {
    Note(*static_cast<std::vector<Met>*>(ctx), kind, blob, hash, author);
}

bool ApplyRowTwo(uint64_t hash) { return hash == 2; }

// Applies the first row; at any other the lane clears its pen.
bool ApplyOneThenClear(uint64_t hash) {
    if (hash == 1) return true;
    g_clearIn->Clear();
    return false;
}

bool Is(const Met& m, Kind kind, uint8_t tag, uint64_t hash, uint8_t slot) {
    return m.kind == kind && m.tag == tag && m.hash == hash && m.author.slot == slot;
}

bool ParkTag(RowPen& pen, Kind kind, uint8_t tag, uint64_t hash, const Author& author) {
    return pen.Park(kind, Bytes{tag}, hash, author);
}

// `n` lines of this kind from one author, rows `first` on; whether every one was taken.
bool Fill(RowPen& pen, Kind kind, uint64_t first, uint64_t n, const Author& author) {
    bool all = true;
    for (uint64_t h = first; h < first + n; ++h)
        all = pen.Park(kind, kind == Kind::Delete ? Bytes{} : Bytes{1}, h, author) && all;
    return all;
}

bool HoldAll(RowPen& pen, uint64_t first, uint64_t n, const Author& author) {
    bool all = true;
    for (uint64_t h = first; h < first + n; ++h) all = pen.HoldDelete(h, author, Clock::time_point{}) && all;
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
    RowPen pen{kName, &Why};
    ParkTag(pen, Kind::Append, 1, 11, Guest(1));
    pen.Park(Kind::Delete, Bytes{}, 12, Guest(2, 7));
    ParkTag(pen, Kind::Append, 3, 13, Guest(1));
    pen.Park(Kind::Delete, Bytes{}, 11, Guest(1));
    check(pen.Parked() == 4, "four lines wait");
    check(pen.ParkedAppend(11) && pen.ParkedAppend(13) && !pen.ParkedAppend(12),
          "a waiting append is found by its row, a waiting delete is not one");
    std::vector<Met> seen;
    pen.ForEachParked(2, &Visit, &seen);
    check(seen.size() == 2 && Is(seen[0], Kind::Append, 1, 11, 1) && Is(seen[1], Kind::Delete, 0, 12, 2),
          "a visit of the first two meets them in order");
    check(seen.size() == 2 && seen[1].author == Guest(2, 7), "a line keeps its author's whole stamp");
    check(pen.Parked() == 4, "a visit takes nothing out");
    g_met.clear();
    check(pen.Drain(&Replay, 16) == 4 && pen.Parked() == 0, "a drain replays all four");
    check(g_met.size() == 4 && Is(g_met[0], Kind::Append, 1, 11, 1) && Is(g_met[1], Kind::Delete, 0, 12, 2) &&
              Is(g_met[2], Kind::Append, 3, 13, 1) && Is(g_met[3], Kind::Delete, 0, 11, 1),
          "appends and deletes come out in the order they went in");
    check(!pen.ParkedAppend(11), "a replayed append waits no more");
    check(pen.EverParked() == 4, "the lines ever taken in are counted");
}

void TestOrderLines(Checker& check) {
    RowPen pen{kName, &Why};
    ParkTag(pen, Kind::Order, 1, 0, HostAuthor());
    check(ParkTag(pen, Kind::Order, 2, 0, HostAuthor()) && pen.Parked() == 1,
          "an order behind the same author's replaces it");
    ParkTag(pen, Kind::Order, 3, 0, Guest(1));
    check(pen.Parked() == 2, "an order behind another slot's does not");
    ParkTag(pen, Kind::Order, 4, 0, Guest(1, 2));
    check(pen.Parked() == 3, "nor one behind the same slot's last occupant's");
    ParkTag(pen, Kind::Order, 5, 0, HostAuthor());
    check(pen.Parked() == 4, "nor one with another author's between it and its own");
    ParkTag(pen, Kind::Append, 6, 15, HostAuthor());
    ParkTag(pen, Kind::Order, 7, 0, HostAuthor());
    check(pen.Parked() == 6, "nor one behind an append of the same author");
    check(pen.EverParked() == 7, "a replacing order is a line taken in");
    g_met.clear();
    pen.Drain(&Replay, 16);
    check(g_met.size() == 6 && g_met[0].tag == 2 && g_met[1].tag == 3 && g_met[2].tag == 4 && g_met[3].tag == 5 &&
              g_met[4].tag == 6 && g_met[5].tag == 7,
          "the replacing order stands where the replaced one stood");
}

void TestOneAuthorsLines(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName, &Why};
    check(Fill(pen, Kind::Append, 1, 255, Guest(1)) && held.Count(Level::Warn) == 0, "255 rows wait unsaid");
    check(ParkTag(pen, Kind::Order, 1, 0, Guest(1)), "the 256th line of one client is taken");
    check(held.Count(Level::Warn) == 1 &&
              held.Holds("row_pen_selftest: 256 rows of slot 1 wait: the selftest holds them"),
          "and why the rows wait is said");
    check(!ParkTag(pen, Kind::Append, 1, 257, Guest(1)) && pen.Parked() == 256, "the 257th is refused");
    check(held.Count(Level::Warn) == 2 && held.Holds("row_pen_selftest: a line from slot 1 REFUSED") &&
              held.Holds("256 lines of one author"),
          "the first refusal is said under the lane's name with its bound");
    check(!ParkTag(pen, Kind::Append, 1, 258, Guest(1)) && held.Count(Level::Warn) == 2,
          "the next refusal of the episode is not said");
    check(ParkTag(pen, Kind::Order, 3, 0, Guest(1)) && pen.Parked() == 256, "a full author's order is still replaced");
    check(ParkTag(pen, Kind::Append, 1, 300, Guest(2)) && pen.Parked() == 257, "another author still gets in");
    check(held.Count(Level::Warn) == 2, "why they wait is said once a stretch");
    g_met.clear();
    check(pen.Drain(&Replay, 1000) == 257 && g_met.size() == 257, "all of them drain");
    check(g_met.size() == 257 && g_met.front().hash == 1 && g_met[254].hash == 255 && g_met[255].tag == 3 &&
              g_met.back().hash == 300,
          "they are the ones taken, in order");
    check(held.Count(Level::Warn) == 3 && held.Holds("2 line(s) were refused"),
          "the count is said when the episode ends");
    check(held.Holds("row_pen_selftest: the 257 waiting rows went in after"), "and that the waiting rows went in");
    check(pen.EverParked() == 258, "a refused line is not one taken in");
    held.Clear();
    check(Fill(pen, Kind::Append, 1, 256, Guest(1)) && held.Count(Level::Warn) == 1,
          "a new stretch says again why they wait");
}

void TestAllClientsLines(Checker& check) {
    RowPen pen{kName, &Why};
    bool all = true;
    for (uint8_t slot = 1; slot <= 4; ++slot) all = Fill(pen, Kind::Append, 1000u * slot, 256, Guest(slot)) && all;
    check(all && pen.Parked() == 1024, "1024 lines of the clients are taken");
    check(!ParkTag(pen, Kind::Append, 1, 1, Guest(5)) && pen.Parked() == 1024,
          "the 1025th is refused, of an author with none");
    check(ParkTag(pen, Kind::Append, 1, 2, HostAuthor()), "the host's still goes in");
    pen.Clear();
    check(Fill(pen, Kind::Append, 1, 256, Guest(5)), "a cleared pen has room again");
}

void TestByteBounds(Checker& check) {
    constexpr size_t kCap = size_t{2} << 20;
    RowPen pen{kName, &Why};
    check(pen.Park(Kind::Append, Bytes(kCap / 2), 1, Guest(1)) &&
              pen.Park(Kind::Append, Bytes(kCap / 2 - 1), 2, Guest(1)) &&
              pen.Park(Kind::Order, Bytes(1, 1), 0, Guest(1)),
          "one client's lines up to 2 MB exactly are taken");
    check(!pen.Park(Kind::Append, Bytes(1), 3, Guest(1)) && pen.Parked() == 3, "one byte more is refused");
    check(!pen.Park(Kind::Order, Bytes(2, 2), 0, Guest(1)), "a replacing order past the bound is refused");
    std::vector<Met> seen;
    pen.ForEachParked(3, &Visit, &seen);
    check(seen.size() == 3 && seen[2].tag == 1 && seen[2].bytes == 1, "and the order it would replace stays");
    check(pen.Park(Kind::Order, Bytes(1, 3), 0, Guest(1)), "a replacing order inside the bound is taken");
    check(pen.Park(Kind::Delete, Bytes{}, 4, Guest(1)) && pen.Parked() == 4,
          "a delete carries no bytes and is taken");
    g_met.clear();
    pen.Drain(&Replay, 16);
    check(pen.Park(Kind::Append, Bytes(kCap), 5, Guest(1)), "a drained pen has all its bytes again");
    bool all = true;
    for (uint8_t slot = 2; slot <= 4; ++slot) all = pen.Park(Kind::Append, Bytes(kCap), slot, Guest(slot)) && all;
    check(all && !pen.Park(Kind::Append, Bytes(1), 6, Guest(5)), "8 MB of all clients, and not one byte more");
    check(pen.Park(Kind::Append, Bytes(1), 7, HostAuthor()), "the host's still goes in");
    pen.Clear();
    check(!pen.Park(Kind::Append, Bytes(kCap + 1), 8, Guest(1)) &&
              pen.Park(Kind::Append, Bytes(kCap), 9, Guest(1)),
          "one line past 2 MB is refused and a cleared pen has all its bytes again");
}

void TestHostPastEveryBound(Checker& check) {
    constexpr size_t kMega = size_t{1} << 20;
    RowPen pen{kName, &Why};
    check(Fill(pen, Kind::Append, 1, 1025, HostAuthor()), "the host's lines are taken past 256 and 1024");
    bool all = true;
    for (uint64_t h = 1; h <= 9; ++h) all = pen.Park(Kind::Append, Bytes(kMega), h, HostAuthor()) && all;
    check(all, "and past 2 MB and 8 MB");
    check(Fill(pen, Kind::Delete, 1, 16385, HostAuthor()), "and its deletes past 4096 and 16384");
    check(HoldAll(pen, 1, 16385, HostAuthor()), "and its held deletes past 4096 and 16384");
    check(Fill(pen, Kind::Append, 1, 256, Guest(1)) && Fill(pen, Kind::Delete, 1, 4096, Guest(1)) &&
              HoldAll(pen, 1, 4096, Guest(1)),
          "what waits of the host's takes no place of a client's");
}

void TestNextOccupant(Checker& check) {
    RowPen pen{kName, &Why};
    Fill(pen, Kind::Append, 1, 256, Guest(1, 1));
    check(!ParkTag(pen, Kind::Append, 1, 257, Guest(1, 1)), "the slot's occupant is full");
    check(Fill(pen, Kind::Append, 1000, 256, Guest(1, 2)) && pen.Parked() == 512,
          "the next occupant of the slot starts at zero while the old one's lines wait");
}

void TestDeleteBounds(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName, &Why};
    check(Fill(pen, Kind::Delete, 1, 4096, Guest(1)), "4096 waiting deletes of one client are taken");
    check(!pen.Park(Kind::Delete, Bytes{}, 5000, Guest(1)) && held.Holds("4096 waiting deletes of one author"),
          "the next is refused at its own bound");
    check(Fill(pen, Kind::Append, 1, 256, Guest(1)), "and takes no place of the lines");
    check(Fill(pen, Kind::Delete, 1, 4096, Guest(2)) && Fill(pen, Kind::Delete, 1, 4096, Guest(3)) &&
              Fill(pen, Kind::Delete, 1, 4096, Guest(4)),
          "16384 of all clients are taken");
    check(!pen.Park(Kind::Delete, Bytes{}, 1, Guest(5)), "the next is refused, of an author with none");
    check(pen.Park(Kind::Delete, Bytes{}, 1, HostAuthor()), "the host's still goes in");
}

void TestPutBack(Checker& check) {
    constexpr size_t kCap = size_t{2} << 20;
    RowPen pen{kName, &Why};
    pen.Park(Kind::Append, Bytes(1, 1), 1, Guest(1));
    pen.Park(Kind::Append, Bytes(kCap - 2, 2), 2, Guest(1));
    pen.Park(Kind::Append, Bytes(1, 3), 3, Guest(1));
    g_met.clear();
    g_refuseHash = 2;
    check(pen.Drain(&Replay, 16) == 1 && pen.Parked() == 2 && MetRows(1, 2), "a refused replay ends the drain");
    check(!pen.Park(Kind::Append, Bytes(2), 4, Guest(1)) && pen.Park(Kind::Append, Bytes(1), 4, Guest(1)),
          "the line put back counts its bytes once");
    g_met.clear();
    g_refuseHash = 0;
    check(pen.Drain(&Replay, 16) == 3 && MetRows(2, 4), "the refused line is at the head");
    Fill(pen, Kind::Append, 1, 256, Guest(1));
    g_refuseHash = 1;
    pen.Drain(&Replay, 16);
    g_refuseHash = 0;
    check(!ParkTag(pen, Kind::Append, 1, 257, Guest(1)), "a line put back counts once: the author stays full");
    pen.Drain(&Replay, 1);
    check(ParkTag(pen, Kind::Append, 1, 257, Guest(1)) && !ParkTag(pen, Kind::Append, 1, 258, Guest(1)),
          "and one line drained makes room for one");
}

void TestBudget(Checker& check) {
    RowPen pen{kName, &Why};
    Fill(pen, Kind::Append, 1, 5, Guest(1));
    g_met.clear();
    check(pen.Drain(&Replay, 2) == 2 && pen.Parked() == 3 && MetRows(1, 2), "a drain stops at its budget");
    check(pen.Drain(&Replay, 0) == 0 && pen.Parked() == 3, "a budget of zero replays nothing");
    g_met.clear();
    check(pen.Drain(&Replay, 16) == 3 && pen.Parked() == 0 && MetRows(3, 5), "the rest follow in order");
    Fill(pen, Kind::Append, 1, 9, Guest(1));
    check(pen.Drain(&Replay, 1) == 1 && pen.Drain(&Replay, 1) == 2 && pen.Drain(&Replay, 1) == 3,
          "each drain of a stretch takes one budget more");
    g_refuseHash = 7;
    check(pen.Drain(&Replay, 1) == 0, "a refused replay takes none");
    g_refuseHash = 0;
    check(pen.Drain(&Replay, 1) == 1 && pen.Drain(&Replay, 1) == 2 && pen.Parked() == 0,
          "and the drain starts again from one budget");
}

void TestClear(Checker& check) {
    RowPen pen{kName, &Why};
    Fill(pen, Kind::Append, 1, 256, Guest(1));
    Fill(pen, Kind::Delete, 1, 4096, Guest(1));
    HoldAll(pen, 1, 4096, Guest(1));
    g_met.clear();
    g_clearIn = &pen;
    const size_t replayed = pen.Drain(&Replay, 16);
    g_clearIn = nullptr;
    check(replayed == 0 && MetRows(1, 1), "a Clear inside a replay ends the drain");
    check(pen.Parked() == 0 && pen.HeldDeletes() == 0, "and nothing is put back");
    check(Fill(pen, Kind::Append, 1, 256, Guest(1)) && Fill(pen, Kind::Delete, 1, 4096, Guest(1)) &&
              HoldAll(pen, 1, 4096, Guest(1)),
          "and a full author fits again after it: the counts are empty");
    check(pen.Clear() == 4352 && pen.Parked() == 0 && pen.HeldDeletes() == 0,
          "a Clear drops both kinds and answers the parked lines dropped");
    HoldAll(pen, 1, 3, Guest(1));
    g_clearIn = &pen;
    pen.RetryDeletes(&ApplyOneThenClear);
    g_clearIn = nullptr;
    check(pen.HeldDeletes() == 0 && HoldAll(pen, 1, 4096, Guest(1)),
          "a Clear inside a retry leaves nothing held and the counts empty");
}

void TestHeldPairs(Checker& check) {
    RowPen pen{kName, &Why};
    const Clock::time_point t0{};
    check(pen.HoldDelete(7, Guest(1), t0) && pen.HoldDelete(7, Guest(2), t0) && pen.HeldDeletes() == 2,
          "two deletes of one row are held");
    check(!pen.ConsumeDelete(8), "an append of another row meets none");
    check(pen.ConsumeDelete(7) && pen.HeldDeletes() == 1, "the first append meets one");
    check(pen.ConsumeDelete(7) && pen.HeldDeletes() == 0, "the second meets the other");
    check(!pen.ConsumeDelete(7), "a third meets none");
}

void TestHeldBounds(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName, &Why};
    const Clock::time_point t0{};
    check(HoldAll(pen, 1, 4096, Guest(1)) && pen.HeldDeletes() == 4096, "4096 deletes of one client are held");
    check(!pen.HoldDelete(5000, Guest(1), t0) && !pen.HoldDelete(5001, Guest(1), t0) && pen.HeldDeletes() == 4096,
          "the next and the one after are refused");
    check(held.Count(Level::Warn) == 1 && held.Holds("row_pen_selftest: tombstone REFUSED") &&
              held.Holds("4096 held deletes of one author"),
          "the first refusal alone is said, under the lane's name with its bound");
    check(pen.ConsumeDelete(1) && !pen.ConsumeDelete(5000), "the first 4096 are the ones held");
    check(pen.HoldDelete(5002, Guest(1), t0), "a consumed delete frees its place");
    check(HoldAll(pen, 10000, 4096, Guest(2)) && HoldAll(pen, 20000, 4096, Guest(3)) &&
              HoldAll(pen, 30000, 4096, Guest(4)),
          "16384 of all clients are held");
    check(!pen.HoldDelete(1, Guest(5), t0), "the next is refused, of an author with none");
    check(pen.HoldDelete(1, HostAuthor(), t0), "the host's is still held");
    check(held.Count(Level::Warn) == 1, "no refusal is said again while any delete is held");
    pen.TickDeletes(false, t0 + seconds(20));
    check(pen.HeldDeletes() == 0 && held.Holds("3 unmatched delete(s) were refused"),
          "and the count is said once none is");
}

void TestHoldTime(Checker& check, ue_wrap::log::Capture& held) {
    held.Clear();
    RowPen pen{kName, &Why};
    const Clock::time_point t0{};
    pen.HoldDelete(1, Guest(1), t0);
    pen.HoldDelete(2, Guest(1), t0 + seconds(5));
    pen.TickDeletes(false, t0 + seconds(20) - milliseconds(1));
    check(pen.HeldDeletes() == 2, "a hold lasts to its last millisecond");
    pen.TickDeletes(false, t0 + seconds(20));
    check(pen.HeldDeletes() == 1 && !pen.ConsumeDelete(1), "at 20 s the older one goes, the younger stays");
    check(held.Count(Level::Warn) == 1 && held.Holds("expired unmatched"), "an expiry is said");
    pen.TickDeletes(true, t0 + seconds(60));
    check(pen.HeldDeletes() == 1, "no held delete goes while the lane waits, past its time too");
    pen.TickDeletes(false, t0 + seconds(64));
    pen.TickDeletes(false, t0 + seconds(84) - milliseconds(1));
    check(pen.HeldDeletes() == 1, "after the wait it has a full hold again");
    pen.TickDeletes(false, t0 + seconds(84));
    check(pen.HeldDeletes() == 0, "and goes at its end");
    pen.HoldDelete(1, Guest(1), t0 + seconds(90));
    pen.HoldDelete(2, Guest(1), t0 + seconds(90) + milliseconds(500));
    pen.TickDeletes(false, t0 + seconds(110));
    pen.TickDeletes(false, t0 + seconds(110) + milliseconds(999));
    check(pen.HeldDeletes() == 1, "an expiry is looked for once a second at most");
    pen.TickDeletes(false, t0 + seconds(111));
    check(pen.HeldDeletes() == 0, "and the next one goes then");
    pen.HoldDelete(1, Guest(1), t0);
    pen.HoldDelete(2, Guest(1), t0);
    pen.HoldDelete(3, Guest(1), t0);
    pen.RetryDeletes(&ApplyRowTwo);
    check(pen.HeldDeletes() == 2 && !pen.ConsumeDelete(2), "a retry retires the delete that applied");
    check(pen.ConsumeDelete(1) && pen.ConsumeDelete(3), "and keeps the others");
}

bool Body() {
    Checker check;
    {
        // The refusals, waits and expiries are made on purpose: their lines are held, not written as the run's.
        ue_wrap::log::Capture held;
        TestOrderKept(check);
        TestOrderLines(check);
        TestOneAuthorsLines(check, held);
        TestAllClientsLines(check);
        TestByteBounds(check);
        TestHostPastEveryBound(check);
        TestNextOccupant(check);
        TestDeleteBounds(check, held);
        TestPutBack(check);
        TestBudget(check);
        TestClear(check);
        TestHeldPairs(check);
        TestHeldBounds(check, held);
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
