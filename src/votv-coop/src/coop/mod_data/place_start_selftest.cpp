// coop/mod_data/place_start_selftest.cpp -- single starts on states a walk does not reach: the marks and rows
// that stop a start, what a waiting change does, the orders, and the download folder.

#include "selftest_world.h"

#include "coop/atomic_file/scratch_tree.h"
#include "ue_wrap/core/log.h"

#include <thread>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace pm = coop::place_mark;
namespace rec = coop::place_record;
namespace scratch_tree = coop::atomic_file::scratch;

rec::Row Personal(const std::wstring& folder) {
    rec::Row row;
    row.personal = folder;
    return row;
}

void Stops(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    SetMark(w.mod, pm::Says::Moved, w.third);
    const auto before = Live(w.mod);
    const Run lost = Start(w.Of());
    check(lost.state.personal.empty() && lost.state.trouble == Trouble::FilesMoved && lost.writes == 0 && Live(w.mod) == before,
          "a default mark `moved` with no row is used, or written over");

    w.Clear();
    rec::Row row;
    row.downloaded = w.third;
    std::error_code ec;
    fs::create_directories(w.third, ec);
    PutRow(w.Of(), row);
    const State emptied = Start(w.Of()).state;
    check(emptied.personal == w.mod && emptied.trouble == Trouble::None && emptied.downloaded == w.third &&
              MarkOf(w.mod) == pm::Says::Here,
          "a mod folder emptied under a row with only `downloaded` is not used as it is");

    w.Clear();
    PutRow(w.Of(), Personal(w.third));
    const State gone = Start(w.Of()).state;
    const bool made = fs::exists(w.third, ec);
    Seed(w.third, "mine");  // a folder with files and no mark
    check(gone.personal.empty() && gone.trouble == Trouble::OutOfReach && !made &&
              Start(w.Of()).state.trouble == Trouble::OutOfReach,
          "a chosen folder that is gone or has no mark is used, or made");

    scratch_tree::Put(w.Of().at.file, "not json");
    const State bad = Start(w.Of()).state;
    check(bad.personal == w.mod && bad.trouble == Trouble::BadRecord && RecordOf(w.Of()).status == rec::Status::BadRecord,
          "a bad record is not told while the mod folder is used");
    scratch_tree::Put(w.Of().at.file, "not json");
    SetMark(w.mod, pm::Says::Moved, w.third);
    check(Start(w.Of()).state.trouble == Trouble::FilesMoved, "a bad record hides a mark `moved`");

    w.Clear();
    Seed(w.mod, "mine");
    PutRow(w.Of(), Personal(L"\\\\server\\x"));
    const Run badRow = Start(w.Of());
    check(badRow.state.personal.empty() && badRow.state.trouble == Trouble::BadRow && badRow.writes == 0,
          "a bad row is read past, or written over by a start");

    bool waited = false;
    {
        const rec::Mutex held(w.mutex.c_str(), 0);
        std::thread([&] {
            const ue_wrap::log::Capture held;  // capture is per thread: its refusal is no finding of the run
            Env env = w.Of();
            env.startWaitMs = 0;
            const State busy = Start(env).state;
            waited = busy.personal.empty() && busy.trouble == Trouble::Busy;
        }).join();
    }
    check(waited, "a start without the record's lock takes a folder");
}

// A `bring` that died with the old folder already marked "moved".
void CutBring(const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    Order(w.Of(), w.chosen, rec::How::Bring);
    for (int k = 1; k < 64 && MarkOf(w.mod) != pm::Says::Moved; ++k) {
        w.Clear();
        Seed(w.mod, "mine");
        Order(w.Of(), w.chosen, rec::How::Bring);
        Env dies = w.Of();
        dies.stopAfter = k;
        Start(dies);
    }
}

void Waiting(Checks& check, const World& w) {
    CutBring(w);
    {
        pm::Lock other;  // another game stands on the new place
        other.Take(w.chosen, pm::Hold::Own, true);
        const State held = Start(w.Of()).state;
        check(held.personal == w.mod && held.waits && !held.changeFailed && Complete(w.mod) &&
                  MarkOf(w.mod) == pm::Says::Here,
              "a cut `bring` whose target is held does not wait with the old folder in force");
    }
    const State after = Start(w.Of()).state;
    check(after.personal == w.chosen && Complete(w.chosen), "a `bring` that waited does not go through");

    // The new place's drive unplugged, then back with older copies.
    std::wstring unplugged;
    const DWORD drives = ::GetLogicalDrives();
    for (wchar_t letter = L'Z'; letter > L'C' && unplugged.empty(); --letter)
        if (!(drives & (1u << (letter - L'A')))) unplugged = std::wstring(1, letter) + L":\\mine";
    w.Clear();
    Seed(w.mod, "mine");
    Start(w.Of());
    rec::Row row;
    row.personalChange = rec::Change{unplugged, rec::How::Bring, false};
    PutRow(w.Of(), row);
    SetMark(w.mod, pm::Says::Moved, unplugged);
    const State away = Start(w.Of()).state;
    check(!unplugged.empty() && away.personal == w.mod && away.waits && away.waitsFor == unplugged && Complete(w.mod) &&
              MarkOf(w.mod) == pm::Says::Here,
          "with the new drive unplugged the old folder is not in force with every file");
    row.personalChange->to = w.chosen;
    PutRow(w.Of(), row);
    Seed(w.chosen, "older");
    SetMark(w.chosen, pm::Says::Taking, w.mod);
    const State back = Start(w.Of()).state;
    check(back.personal == w.chosen && Complete(w.chosen) && Kept(w.root, "older") && Kept(w.root, "mine"),
          "a target back with older copies of a cut `bring` is refused");
}

// A game that runs: its orders, their answers and the record they leave.
void Orders(Checks& check, const World& w) {
    w.Clear();
    Seed(w.mod, "mine");
    auto running = std::make_unique<Places>(w.Of());  // it holds the folder's mark: released before the next case
    Places& places = *running;
    places.Start();
    const Answer first = places.ChangePersonal(w.chosen, rec::How::Bring);
    const Answer second = places.ChangePersonal(w.third, rec::How::Bring);
    rec::Reading read = RecordOf(w.Of());
    check(first.taken && !first.replaced && second.taken && second.replaced && read.row && read.row->personalChange &&
              read.row->personalChange->to == w.third,
          "a second order does not replace the first and say so");
    const Answer cancelled = places.CancelChange(Group::Personal);
    check(cancelled.taken && !RecordOf(w.Of()).row, "a cancelled order stays in the record");
    const Answer inside = places.ChangePersonal(w.Of().around.game + L"\\x", rec::How::Bring);
    check(!inside.taken && inside.refusal == coop::place_rules::Refusal::InsideGame && !RecordOf(w.Of()).row,
          "a refused folder is written into the record");
    running.reset();

    CutBring(w);
    {
        pm::Lock other;  // the cut `bring` waits, and the player orders `start` in that game
        other.Take(w.chosen, pm::Hold::Own, true);
        Order(w.Of(), w.mod, rec::How::Start);
    }
    const State started = Start(w.Of()).state;
    check(started.personal == w.mod && started.trouble == Trouble::None && Complete(w.mod) && !RecordOf(w.Of()).row,
          "`start` after a cut `bring` does not leave the mod folder in force");

    w.Clear();
    PutRow(w.Of(), Personal(w.third));
    Places lost(w.Of());
    lost.Start();
    const Answer bring = lost.ChangePersonal(w.chosen, rec::How::Bring);
    const Answer start = lost.ChangePersonal(w.mod, rec::How::Start);
    const State fresh = Start(w.Of()).state;
    check(!bring.taken && start.taken && fresh.personal == w.mod && fresh.trouble == Trouble::None && !RecordOf(w.Of()).row,
          "`start` after an out of reach folder does not use the mod folder, or `bring` is taken there");

    w.Clear();
    Seed(w.chosen, "theirs");
    SetMark(w.mod, pm::Says::Moved, w.third);
    Order(w.Of(), w.chosen, rec::How::Use);
    const State used = Start(w.Of()).state;
    check(used.personal == w.chosen && used.trouble == Trouble::None && MarkOf(w.mod) == pm::Says::Moved,
          "`use` does not run while the mod folder's files are gone");

    w.Clear();
    Seed(w.mod, "mine");
    Seed(w.chosen, "theirs");
    Order(w.Of(), w.chosen, rec::How::Use);
    std::error_code ec;
    fs::remove(fs::path(w.chosen) / L"multivoid_identity.key", ec);
    const auto mod = Live(w.mod), chosen = Live(w.chosen);
    const State keyless = Start(w.Of()).state;
    check(keyless.changeFailed && keyless.personal == w.mod && Live(w.mod) == mod && Live(w.chosen) == chosen,
          "`use` of a folder that lost its key since the order goes through");

    // The old folder emptied by another game: the change that fails must not hand it back as this player's.
    w.Clear();
    Seed(w.chosen, "mine");
    SetMark(w.chosen, pm::Says::Here);
    SetMark(w.mod, pm::Says::Moved, w.chosen);
    rec::Row row;
    row.personalChange = rec::Change{w.chosen, rec::How::Bring, false};
    PutRow(w.Of(), row);
    const State emptied = Start(w.Of()).state;
    check(emptied.changeFailed && emptied.personal.empty() && emptied.trouble == Trouble::FilesMoved &&
              MarkOf(w.mod) == pm::Says::Moved,
          "a failed change hands back an emptied folder");
}

void Leaving(Checks& check, const World& w) {
    w.Clear();
    Seed(w.chosen, "mine");
    SetMark(w.chosen, pm::Says::Here);
    rec::Row row = Personal(w.chosen);
    row.leaving = w.third;
    PutRow(w.Of(), row);
    const State gone = Start(w.Of()).state;
    rec::Reading read = RecordOf(w.Of());
    check(gone.personal == w.chosen && read.row && read.row->leaving.empty(), "`leaving` of a folder that is gone stays");

    PutRow(w.Of(), row);
    Seed(w.third, "theirs");
    SetMark(w.third, pm::Says::Here);
    const auto third = Live(w.third);
    Start(w.Of());
    read = RecordOf(w.Of());
    check(read.row && read.row->leaving.empty() && Live(w.third) == third, "`leaving` that says `here` again is touched");
}

// The chosen folder lost its mark: nothing is in force, and `use` of that very folder takes it again.
void Again(Checks& check, const World& w) {
    w.Clear();
    Seed(w.chosen, "mine");
    PutRow(w.Of(), Personal(w.chosen));
    const State lost = Start(w.Of()).state;
    const Answer ordered = Order(w.Of(), w.chosen, rec::How::Use);
    const State taken = Start(w.Of()).state;
    check(lost.trouble == Trouble::OutOfReach && ordered.taken && taken.personal == w.chosen &&
              taken.trouble == Trouble::None,
          "`use` of the chosen folder whose mark is gone is not recorded");

    Places places(w.Of());
    check(!places.LookAt(L"\\\\?\\multivoid-selftest").ok, "a text that is no folder of this PC is looked into");
}

// An order whose old folder cannot be asked is cancelled or replaced all the same: the row records that a
// `moved` mark there is void.
void Away(Checks& check, const World& w) {
    wchar_t letter = 0;
    for (wchar_t c = L'Z'; c >= L'D' && !letter; --c) {
        const std::wstring root = {c, L':', L'\\'};
        if (::GetDriveTypeW(root.c_str()) == DRIVE_NO_ROOT_DIR) letter = c;
    }
    if (!letter) return;
    w.Clear();
    rec::Row row = Personal(std::wstring{letter, L':', L'\\', L'x'});
    row.personalChange = rec::Change{w.chosen, rec::How::Bring, false};
    PutRow(w.Of(), row);
    Places places(w.Of());
    places.Start();
    const Answer cancelled = places.CancelChange(Group::Personal);
    const Answer replaced = places.ChangePersonal(w.third, rec::How::Use);
    const rec::Reading read = RecordOf(w.Of());
    check(cancelled.taken && replaced.taken && read.row && read.row->undone && read.row->undone->to == w.chosen &&
              read.row->personalChange && read.row->personalChange->to == w.third,
          "an order whose old folder is away is not cancelled and replaced, its mark recorded as void");
}

// Runs last: its game stays up, holding the folder's mark, to the end of the cases.
void Downloads(Checks& check, const World& w) {
    w.Clear();
    Places asks(w.Of());
    asks.Start();
    const Answer ordered = asks.ChangeDownloaded(w.third);
    Places places(w.Of());
    const State moved = places.Start();
    const std::wstring leaving = places.LeavingDownloaded();
    places.LeftDownloaded();
    rec::Reading read = RecordOf(w.Of());
    check(ordered.taken && moved.downloaded == w.third && leaving == w.mod && read.row && read.row->downloaded == w.third &&
              read.row->leavingDownloaded.empty() && places.LeavingDownloaded().empty(),
          "a changed download folder does not ask for the old one to be emptied, once");

    Env other = w.Of(L"ours");
    other.at.mod = coop::place_rules::Canonical(w.chosen);
    rec::Row theirs;
    theirs.downloaded = w.third;
    PutRow(other, theirs);
    asks.ChangeDownloaded(w.mod);
    Places shared(w.Of());
    const State home = shared.Start();
    check(home.downloaded == w.mod && shared.LeavingDownloaded().empty(), "a cache another install names is emptied");

    std::error_code ec;
    fs::remove_all(w.third, ec);
    rec::Row row;
    row.downloaded = w.third;
    PutRow(w.Of(), row);
    const State none = Start(w.Of()).state;
    check(none.downloaded.empty() && none.personal == w.mod && !fs::exists(w.third, ec),
          "a chosen download folder that is missing is made, or another is used");
}

}  // namespace

void RunStartCases(Checks& check, const std::filesystem::path& scratch) {
    const World w(scratch / L"start");
    Stops(check, w);
    Waiting(check, w);
    Orders(check, w);
    Leaving(check, w);
    Again(check, w);
    Away(check, w);
    Downloads(check, w);
    check(!w.stuck, "a case of the starts left its scratch world held");
}

}  // namespace coop::data_place::selftest
