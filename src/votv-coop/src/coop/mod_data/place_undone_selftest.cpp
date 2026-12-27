// coop/mod_data/place_undone_selftest.cpp -- a change that did not happen while the old folder could not be
// asked: its order goes all the same, the row records the `moved` mark left there as void, and the folder is
// this player's again when it is back. A folder is put away here by shutting its mark to every read.

#include "selftest_world.h"

#include "coop/atomic_file/atomic_file.h"

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace pm = coop::place_mark;
namespace rec = coop::place_record;

// The player's files in `chosen`, a `how` to `third` ordered and cut just after `chosen` says `moved`, and
// `chosen` then away. Returns the path that was shut; "" when no cut left that state.
std::wstring Away(const World& w, rec::How how) {
    for (int k = 1; k < 12; ++k) {
        w.Clear();
        Seed(w.chosen, "mine");
        SetMark(w.chosen, pm::Says::Here);
        if (how == rec::How::Use) Seed(w.third, "theirs");
        rec::Row row;
        row.personal = w.chosen;
        PutRow(w.Of(), row);
        Order(w.Of(), w.third, how);
        Env dies = w.Of();
        dies.stopAfter = k;
        Start(dies);
        if (MarkOf(w.chosen) != pm::Says::Moved) continue;
        const std::wstring mark = pm::PathIn(w.chosen);
        return Shut(mark, true) ? mark : std::wstring();
    }
    return {};
}

// The folder is back: the next start has it in force with every file, and nothing of the record is left void.
bool Home(const World& w) {
    const State state = Start(w.Of()).state;
    const rec::Reading read = RecordOf(w.Of());
    return state.personal == w.chosen && state.trouble == Trouble::None && Complete(w.chosen) &&
           MarkOf(w.chosen) == pm::Says::Here && read.row && !read.row->undone;
}

void Cancel(Checks& check, const World& w) {
    const std::wstring shut = Away(w, rec::How::Bring);
    Places places(w.Of());
    places.Start();
    const Answer cancelled = places.CancelChange(Group::Personal);
    const rec::Reading read = RecordOf(w.Of());
    Shut(shut, false);
    check(!shut.empty() && cancelled.taken && read.row && !read.row->personalChange && read.row->undone && Home(w),
          "a `bring` whose old folder is away cannot be cancelled, or costs the player that folder");
}

// The drive is there and the folder is not: another stick took its letter, or somebody renamed it.
void Renamed(Checks& check, const World& w) {
    const std::wstring shut = Away(w, rec::How::Bring);
    Shut(shut, false);
    std::error_code ec, back;
    const fs::path aside = w.chosen + L".aside";
    fs::rename(w.chosen, aside, ec);
    Places places(w.Of());
    places.Start();
    const Answer cancelled = places.CancelChange(Group::Personal);
    const rec::Reading read = RecordOf(w.Of());
    fs::rename(aside, w.chosen, back);
    check(!shut.empty() && !ec && !back && cancelled.taken && read.row && read.row->undone && Home(w),
          "a cancel while the old folder is not on its drive costs the player that folder");
}

void Replace(Checks& check, const World& w) {
    const std::wstring shut = Away(w, rec::How::Bring);
    Places places(w.Of());
    places.Start();
    const Answer start = places.ChangePersonal(w.mod, rec::How::Start);
    const Answer cancelled = places.CancelChange(Group::Personal);
    Shut(shut, false);
    check(!shut.empty() && start.taken && start.replaced && cancelled.taken && Home(w),
          "a `bring` whose old folder is away cannot be replaced, or that costs the player the folder");
}

// The mod's folder is used meanwhile, then the old folder is taken again by `use`.
void Meanwhile(Checks& check, const World& w) {
    const std::wstring shut = Away(w, rec::How::Bring);
    Order(w.Of(), w.mod, rec::How::Start);
    const State there = Start(w.Of()).state;
    Shut(shut, false);
    const Answer use = Order(w.Of(), w.chosen, rec::How::Use);
    const State back = Start(w.Of()).state;
    const rec::Reading read = RecordOf(w.Of());
    check(!shut.empty() && there.personal == w.mod && use.taken && back.personal == w.chosen && !back.changeFailed &&
              Complete(w.chosen) && MarkOf(w.chosen) == pm::Says::Here && read.row && !read.row->undone,
          "`use` of the old folder, away while another was used, does not take it");
}

// A cut `use` whose next start finds no old folder, and fails on the new one.
void Unused(Checks& check, const World& w) {
    const std::wstring shut = Away(w, rec::How::Use);
    std::error_code ec;
    fs::remove(fs::path(w.third) / L"multivoid_identity.key", ec);
    const State failed = Start(w.Of()).state;
    const rec::Reading read = RecordOf(w.Of());
    Shut(shut, false);
    check(!shut.empty() && failed.changeFailed && read.row && !read.row->personalChange && read.row->undone && Home(w),
          "a `use` that fails with the old folder away costs the player that folder");
}

// What the record voids is one folder's `moved` to one target, while that folder holds files.
void Others(Checks& check, const World& w) {
    const auto start = [&](pm::Says says, const std::wstring& named, bool files) {
        w.Clear();
        if (files) Seed(w.chosen, "mine");
        SetMark(w.chosen, says, named);
        rec::Row row;
        row.personal = w.chosen;
        row.undone = rec::Undone{w.chosen, w.third};
        PutRow(w.Of(), row);
        return Start(w.Of()).state;
    };
    const State emptied = start(pm::Says::Moved, w.third, false);
    check(emptied.personal.empty() && emptied.trouble == Trouble::FilesMoved && MarkOf(w.chosen) == pm::Says::Moved,
          "a void mark over an emptied folder takes it");
    const State elsewhere = start(pm::Says::Moved, w.mod, true);
    check(elsewhere.personal.empty() && elsewhere.trouble == Trouble::FilesMoved,
          "another install's `moved` to another folder counts as void");
    const State whole = start(pm::Says::Here, {}, true);
    const rec::Reading read = RecordOf(w.Of());
    check(whole.personal == w.chosen && read.row && !read.row->undone,
          "a void mark that the folder no longer bears out stays in the record");
}

}  // namespace

void RunUndoneCases(Checks& check, const std::filesystem::path& scratch) {
    const World w(scratch / L"undone");
    if (!coop::atomic_file::VolumeKeepsAcls(scratch)) return;
    Cancel(check, w);
    Renamed(check, w);
    Replace(check, w);
    Meanwhile(check, w);
    Unused(check, w);
    Others(check, w);
    check(!w.stuck, "a case of the void marks left its scratch world held");
}

}  // namespace coop::data_place::selftest
