// coop/player/player_profile_store_selftest.cpp -- the boot selftest of a set meeting a save name (player_profile_sets.h
// and player_profile_record.h) and of what a backup takes of the sets, on scratch folders of made-up files and save files. No real set is read and the store's
// own state is not touched.

#include "coop/player/player_profile_store.h"

#include "coop/atomic_file/scratch_tree.h"
#include "coop/save/slot_lock.h"
#include "player_profile_files.h"   // co-located: a profile file's text
#include "player_profile_owed.h"    // co-located: what a save froze that did not reach its file
#include "player_profile_record.h"  // co-located: what a folder says about itself
#include "player_profile_selftest.h"  // co-located: a case's folder, a held file and the count
#include "player_profile_sets.h"    // co-located: a set meeting a save name, on a named folder
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <atomic>
#include <chrono>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace coop::player_profile_store {
namespace {

namespace fs = std::filesystem;
namespace scratch = coop::atomic_file::scratch;

using record::Kind;
using scratch::Put;
using selftest::Case;
using selftest::Files;
using selftest::Hold;
using selftest::kGuidFile;
using selftest::kName;
using selftest::Make;
using selftest::Verdict;
using sets::How;
using sets::Resolved;

constexpr const wchar_t* kOriginalFile = L"0123456789abcdef0123456789abcdef.v3.json";
const std::string kOriginal = "0123456789abcdef0123456789abcdef.v3.json";
// Profiles set aside as unreadable, both name forms: they go where the set goes and are no set.
const std::string kUnread = kName + ".unread-100", kUnreadBak = kName + ".bak.unread-100";

// A set brought to another name (a followed save).
void Following(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    {
        Case c = Make(root, L"reused");
        c.PutSet(L"M", "live");
        c.PutSet(L"M_SUB_0", "stranger");
        check(sets::Bring(c.at, L"M", L"M_SUB_0", How::Follow, {}) &&
                  c.All() == Files{"M/" + kName + "=live", "M_SUB_0.kept-/" + kName + "=stranger",
                                   "M_SUB_0/" + kName + "=live"} &&
                  c.KindOf(L"M") == Kind::Whole && c.KindOf(L"M_SUB_0") == Kind::Whole,
              "a reused save name does not take the followed set and keep the old one");
    }
    {
        Case c = Make(root, L"empty");
        c.PutRecord(L"s1", "state=whole\ncut=1\n");
        c.PutSet(L"s2", "stranger");
        check(sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) &&
                  c.All() == Files{"s2.kept-/" + kName + "=stranger"} && c.KindOf(L"s2") == Kind::Whole,
              "an empty old folder does not stop a follow, or loses what was there");
    }
    {
        Case c = Make(root, L"no-file");
        c.PutSet(L"s2", "there");
        check(!sets::Bring(c.at, L"nowhere", L"s2", How::Follow, {}) && c.All() == Files{"s2/" + kName + "=there"} &&
                  c.KindOf(L"s2") == Kind::Legacy,
              "a folder that is no set is copied from");
        check(sets::Bring(c.at, L"", L"s2", How::Follow, {}) && c.All() == Files{"s2.kept-/" + kName + "=there"} &&
                  c.KindOf(L"s2") == Kind::Whole,
              "a world with no file yet does not clear the name it is saved to");
    }
    {
        Case c = Make(root, L"mine");
        c.PutSet(L"s1", "v2");
        c.PutRecord(L"s2", "state=whole\ncut=1\n");
        c.PutSet(L"s2", "v1");
        check(sets::Bring(c.at, L"s1", L"s2", How::Follow, "1") &&
                  c.All() == Files{"s1/" + kName + "=v2", "s2/" + kName + "=v2"},
              "the world's own folder is not updated in place");
    }
    {
        Case c = Make(root, L"theirs");
        c.PutSet(L"s1", "v2");
        c.PutRecord(L"s2", "state=whole\ncut=1\n");
        c.PutSet(L"s2", "v1");
        check(sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) &&
                  c.All() == Files{"s1/" + kName + "=v2", "s2.kept-/" + kName + "=v1", "s2/" + kName + "=v2"},
              "another world's file is written over");
    }
    {
        Case c = Make(root, L"unread-follow");
        c.PutSet(L"s1", "live");
        Put(c.Slot(L"s1") / kUnread, "mine");
        Put(c.Slot(L"s1") / kUnreadBak, "mine-bak");
        const std::string original = files::FileText({1, 2, 3}, "n");  // a kept original is a profile file
        Put(c.Slot(L"s1") / kOriginalFile, original.c_str());
        Put(c.Slot(L"s2") / kUnread, "theirs");
        check(sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) &&
                  c.All() == Files{"s1/" + kUnreadBak + "=mine-bak", "s1/" + kUnread + "=mine", "s1/" + kName + "=live",
                                   "s1/" + kOriginal + "=" + original, "s2/" + kUnreadBak + "=mine-bak",
                                   "s2/" + kUnread + "=theirs", "s2/" + kName + "=live", "s2/" + kOriginal + "=" + original},
              "a followed save loses an unread file or a kept original, or writes over one");
    }
    // Stopped after each step, then run again: the same end.
    for (int step = 1; step <= 4; ++step) {
        Case c = Make(root, (L"stopped-" + std::to_wstring(step)).c_str());
        c.PutSet(L"s1", "live");
        c.PutSet(L"s2", "stranger");
        c.at.stopAfter = step;
        const bool stopped = !sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) && c.KindOf(L"s2") == Kind::Behind;
        c.at.stopAfter = 0;
        check(stopped && sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) && c.KindOf(L"s2") == Kind::Whole &&
                  c.All() == Files{"s1/" + kName + "=live", "s2.kept-/" + kName + "=stranger", "s2/" + kName + "=live"},
              "a set brought in two goes does not end as in one");
    }
    {
        // Stopped before the listing, onto the set of another branch: run again, that set is kept.
        Case c = Make(root, L"stopped-branch");
        c.PutSet(L"s1", "live");
        c.PutRecord(L"s2", "state=whole\ncut=9\n");
        c.PutSet(L"s2", "branch");
        c.at.stopAfter = 1;
        const bool stopped = !sets::Bring(c.at, L"s1", L"s2", How::Follow, "9");
        c.at.stopAfter = 0;
        check(stopped && sets::Bring(c.at, L"s1", L"s2", How::Follow, "9") &&
                  c.All() == Files{"s1/" + kName + "=live", "s2.kept-/" + kName + "=branch", "s2/" + kName + "=live"},
              "a try made again writes over a set that was not this world's");
    }
    {
        Case c = Make(root, L"held-target");
        c.PutSet(L"s1", "new");
        c.PutRecord(L"s2", "state=whole\ncut=1\n");
        c.PutSet(L"s2", "old");
        const HANDLE held = Hold(c.Slot(L"s2") / kGuidFile, FILE_SHARE_READ);
        check(held != INVALID_HANDLE_VALUE && !sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) &&
                  c.KindOf(L"s2") == Kind::Behind && c.All() == Files{"s1/" + kName + "=new", "s2/" + kName + "=old"},
              "a file another program holds does not leave the folder marked behind");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
        check(sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) && c.KindOf(L"s2") == Kind::Whole &&
                  c.All() == Files{"s1/" + kName + "=new", "s2.kept-/" + kName + "=old", "s2/" + kName + "=new"},
              "a folder left behind is not finished by the next try");
    }
}

// What the read of a stored profile comes to.
void Reading(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    Case c = Make(root, L"reading");
    const fs::path file = c.Slot(L"s") / kGuidFile, bak = fs::path(file).concat(L".bak");
    const std::vector<uint8_t> want{1, 2, 3};
    std::vector<uint8_t> blob;
    check(files::ReadProfile(file, blob) == files::Read::Absent, "no file does not read absent");
    Put(file, "junk");
    check(files::ReadProfile(file, blob) == files::Read::Bad, "a file that is no profile does not read bad");
    Put(bak, files::FileText(want, "n").c_str());
    check(files::ReadProfile(file, blob) == files::Read::Ok && blob == want, "a bad file does not give its .bak");
    const HANDLE held = Hold(file, 0);
    check(held != INVALID_HANDLE_VALUE && files::ReadProfile(file, blob) == files::Read::CannotOpen,
          "a file that cannot be opened is read as its .bak");
    if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
}

// A save copied by the game's save list.
void Duplicating(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    {
        Case c = Make(root, L"dup-twice");
        c.PutSet(L"s", "live");
        check(sets::Duplicate(c.at, L"s", L"s_0") && sets::Duplicate(c.at, L"s", L"s_1") &&
                  c.All() == Files{"s/" + kName + "=live", "s_0/" + kName + "=live", "s_1/" + kName + "=live"} &&
                  c.KindOf(L"s") == Kind::Whole && c.KindOf(L"s_1") == Kind::Whole,
              "two duplicates in a row do not both take the set");
    }
    {
        Case c = Make(root, L"dup-bare");
        check(sets::Duplicate(c.at, L"s", L"s_0") && c.All().empty() && c.KindOf(L"s") == Kind::Whole &&
                  c.KindOf(L"s_0") == Kind::Whole,
              "a duplicate of a save with no set does not stand empty");
    }
    {
        // The source has none of its own: it takes its main save's before it is copied.
        Case c = Make(root, L"dup-unknown");
        c.PutSet(L"M", "live");
        c.Save(L"M", 2);
        c.Save(L"M_SUB_0", 1);
        check(sets::Duplicate(c.at, L"M_SUB_0", L"M_SUB_1") &&
                  c.All() == Files{"M/" + kName + "=live", "M_SUB_0/" + kName + "=live", "M_SUB_1/" + kName + "=live"},
              "a duplicate of a save with no set of its own copies nothing");
    }
    {
        Case c = Make(root, L"dup-held");
        c.PutSet(L"s", "new");
        c.PutSet(L"s_0", "old");
        const HANDLE held = Hold(c.Slot(L"s_0") / kGuidFile, FILE_SHARE_READ);
        check(held != INVALID_HANDLE_VALUE && !sets::Duplicate(c.at, L"s", L"s_0") && c.KindOf(L"s_0") == Kind::Behind,
              "a duplicate that could not be brought does not read behind");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
        check(sets::Resolve(c.at, L"s_0") == Resolved::Ready &&
                  c.All() == Files{"s/" + kName + "=new", "s_0.kept-/" + kName + "=old", "s_0/" + kName + "=new"},
              "a duplicate left behind is not finished at the next load");
    }
}

// A loaded world's set: finished, taken from the same main save's folders, or left alone.
void Loading(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    {
        Case c = Make(root, L"behind-same");
        c.PutSet(L"s1", "live");
        c.PutRecord(L"s1", "state=whole\ncut=1\n");
        c.PutRecord(L"s2", "state=behind\nfrom=s1\ncut=1\nadopt=0\n");
        c.PutSet(L"s2", "x");
        check(sets::Resolve(c.at, L"s2") == Resolved::Ready &&
                  c.All() == Files{"s1/" + kName + "=live", "s2.kept-/" + kName + "=x", "s2/" + kName + "=live"} &&
                  c.Look(L"s2").record.adopted.empty(),
              "a folder behind the same state of its source is not finished from it");
    }
    {
        Case c = Make(root, L"behind-adoption");
        c.PutSet(L"s1", "live");
        c.PutRecord(L"s1", "state=whole\ncut=1\n");
        c.PutRecord(L"s2", "state=behind\nfrom=s1\ncut=1\nadopt=1\n");
        check(sets::Resolve(c.at, L"s2") == Resolved::Ready && sets::Untold(c.at, L"s2") == L"s1",
              "an adoption finished later is not told");
    }
    {
        Case c = Make(root, L"behind-moved-on");
        c.PutSet(L"M", "later");
        c.PutRecord(L"M", "state=whole\ncut=2\n");
        c.PutRecord(L"M_SUB_1", "state=behind\nfrom=M\ncut=1\nadopt=0\n");
        c.Save(L"M", 3);
        c.Save(L"M_SUB_1", 2);
        check(sets::Resolve(c.at, L"M_SUB_1") == Resolved::Ready && sets::Untold(c.at, L"M_SUB_1") == L"M",
              "a source cut again is copied as if it were the state left behind");
        sets::Told(c.at, L"M_SUB_1");
        check(sets::Untold(c.at, L"M_SUB_1").empty() && c.KindOf(L"M_SUB_1") == Kind::Whole,
              "an adoption told stays untold");
    }
    {
        Case c = Make(root, L"adopt-older");
        c.PutSet(L"M", "main");
        c.PutSet(L"M_SUB_0", "sub0");
        c.PutSet(L"M_SUB_1", "sub1");
        c.PutSet(L"N", "other");
        c.Save(L"M", 30);
        c.Save(L"M_SUB_0", 10);
        c.Save(L"M_SUB_1", 1);
        c.Save(L"N", 6);
        c.Save(L"M_SUB_2", 5);
        check(sets::Resolve(c.at, L"M_SUB_2") == Resolved::Ready && sets::Untold(c.at, L"M_SUB_2") == L"M_SUB_0" &&
                  c.All() == Files{"M/" + kName + "=main", "M_SUB_0/" + kName + "=sub0", "M_SUB_1/" + kName + "=sub1",
                                   "M_SUB_2/" + kName + "=sub0", "N/" + kName + "=other"},
              "the newest set not newer than the save is not the one taken");
    }
    {
        Case c = Make(root, L"adopt-newer");
        c.PutSet(L"M", "main");
        c.PutSet(L"M_SUB_0", "sub0");
        c.PutSet(L"M_SUB_3", "no-save");
        c.PutSet(L"M_SUB_4", "behind");
        c.PutRecord(L"M_SUB_4", "state=behind\nfrom=M\ncut=1\nadopt=0\n");
        c.Save(L"M", 10);
        c.Save(L"M_SUB_0", 2);
        c.Save(L"M_SUB_4", 30);
        c.Save(L"M_SUB_2", 40);
        check(sets::Resolve(c.at, L"M_SUB_2") == Resolved::Ready && sets::Untold(c.at, L"M_SUB_2") == L"M",
              "with no older set the oldest newer one is not taken, or a folder left behind is");
    }
    {
        Case c = Make(root, L"nothing-to-take");
        c.PutSet(L"N", "other");
        c.Save(L"N", 1);
        check(sets::Resolve(c.at, L"M") == Resolved::Ready && c.KindOf(L"M") == Kind::Whole &&
                  c.All() == Files{"N/" + kName + "=other"} && sets::Untold(c.at, L"M").empty(),
              "a save with no set to take is not recorded empty");
    }
    {
        Case c = Make(root, L"refused");
        c.PutSet(L"M", "main");
        c.PutRecord(L"M", "state=whole\ncut=1\n");
        c.Save(L"M", 2);
        const HANDLE held = Hold(c.Slot(L"M"), 0);
        check(held != INVALID_HANDLE_VALUE && sets::Resolve(c.at, L"M_SUB_0") == Resolved::Failed &&
                  c.KindOf(L"M_SUB_0") == Kind::Unknown,
              "a folder that cannot be listed counts as no set to take");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
    }
    {
        Case c = Make(root, L"record-held");
        c.PutSet(L"s1", "live");
        c.PutRecord(L"s2", "state=whole\ncut=1\n");
        c.PutSet(L"s2", "there");
        const HANDLE held = Hold(c.Slot(L"s2") / record::kFileName, 0);
        check(held != INVALID_HANDLE_VALUE && sets::Resolve(c.at, L"s2") == Resolved::Failed &&
                  !sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) &&
                  c.All() == Files{"s1/" + kName + "=live", "s2/" + kName + "=there"},
              "a folder whose record cannot be opened is read or written");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
    }
    {
        Case c = Make(root, L"damaged");
        c.PutRecord(L"s1", "garbage");
        c.PutSet(L"s1", "older");
        check(c.KindOf(L"s1") == Kind::Legacy && sets::Resolve(c.at, L"s1") == Resolved::Ready,
              "a record that is none does not count as none");
    }
    {
        Case c = Make(root, L"strangers");
        c.PutRecord(L"s1", "state=strangers\n");
        c.PutSet(L"s1", "older");
        check(sets::Resolve(c.at, L"s1") == Resolved::Ready && c.All() == Files{"s1.kept-/" + kName + "=older"} &&
                  c.KindOf(L"s1") == Kind::Whole,
              "the files of another world are read");
    }
}

// What a save writes beside itself, and what a new save does to its name.
void Saving(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    {
        Case c = Make(root, L"cut-record");
        check(sets::BeginCut(c.at, L"s1", false) && c.KindOf(L"s1") == Kind::Whole,
              "a counted save leaves no record");
        const std::string first = c.Look(L"s1").record.cut;
        check(sets::BeginCut(c.at, L"s1", false) && c.Look(L"s1").record.cut == first &&
                  sets::BeginCut(c.at, L"s1", true) && c.Look(L"s1").record.cut != first,
              "a new state of the folder keeps its old id");
        c.PutRecord(L"s2", "state=behind\nfrom=s1\ncut=1\nadopt=0\n");
        check(!sets::BeginCut(c.at, L"s2", true) && c.KindOf(L"s2") == Kind::Behind,
              "profiles are written into a folder left behind");
    }
    {
        // The loaded set could not be resolved: the save writes a record beside its file and nothing else.
        Case c = Make(root, L"mark");
        c.PutSet(L"M", "live");
        c.PutRecord(L"M", "state=whole\ncut=7\n");
        const auto behind = [&c](const wchar_t* loaded, const wchar_t* written) {
            return sets::Mark(c.at, written, sets::LineFor(c.at, loaded), loaded);
        };
        check(behind(L"M", L"M_SUB_0") && c.KindOf(L"M_SUB_0") == Kind::Behind &&
                  c.Look(L"M_SUB_0").record.from == L"M" && c.Look(L"M_SUB_0").record.cut == "7" &&
                  c.All() == Files{"M/" + kName + "=live"},
              "a save while the set is unreachable writes more than a mark");
        check(behind(L"M_SUB_0", L"M_SUB_1") && c.Look(L"M_SUB_1").record.from == L"M" && behind(L"M", L"M") &&
                  c.KindOf(L"M") == Kind::Whole,
              "a mark does not carry on from the mark before, or marks the set itself");
    }
    {
        Case c = Make(root, L"new-save");
        c.PutSet(L"s1", "older");
        Put(c.Slot(L"s1") / kUnread, "u");
        check(sets::Forget(c.at, L"s1") == 2 &&
                  c.All() == Files{"s1.kept-/" + kUnread + "=u", "s1.kept-/" + kName + "=older"} &&
                  c.KindOf(L"s1") == Kind::Whole,
              "a new save does not clear its name, or loses a file");
    }
    {
        Case c = Make(root, L"new-beside-subs");
        c.PutSet(L"M_SUB_0", "old");
        c.Save(L"M_SUB_0", 1);
        check(sets::Forget(c.at, L"M") == 0 && sets::Resolve(c.at, L"M") == Resolved::Ready &&
                  c.All() == Files{"M_SUB_0/" + kName + "=old"} && sets::Untold(c.at, L"M").empty(),
              "a new save takes the set a deleted save of its name left in a subsave");
    }
    {
        // A file another program holds: it cannot be moved.
        Case c = Make(root, L"stuck");
        c.PutSet(L"s1", "older");
        const HANDLE held = Hold(c.Slot(L"s1") / kGuidFile, FILE_SHARE_READ);
        const Files old{"s1/" + kName + "=older"};
        check(held != INVALID_HANDLE_VALUE && sets::Forget(c.at, L"s1") == 0 && sets::LeftAlone(c.at, L"s1") &&
                  sets::Dir(c.at, L"s1").empty() && c.KindOf(L"s1") == Kind::Strangers,
              "a set a new save cannot move is still read under its name");
        check(!sets::Bring(c.at, L"s1", L"s2", How::Follow, {}) &&
                  !sets::Bring(c.at, L"", L"s1", How::Follow, {}) && sets::Resolve(c.at, L"s1") == Resolved::NoSet &&
                  c.All() == old,
              "a folder left alone is copied from or written into");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
        check(sets::Forget(c.at, L"s1") == 1 && !sets::LeftAlone(c.at, L"s1") &&
                  c.All() == Files{"s1.kept-/" + kName + "=older"} && c.KindOf(L"s1") == Kind::Whole,
              "a later new save does not clear a folder left alone");
    }
}

// Runs `work` while another thread holds the lock of `slot`: as another game does (`ours` false), or as this process's
// hosted session does. False when the other thread could not take the lock, and `work` did not run.
template <class Work>
bool WhileHeld(const std::wstring& scope, const wchar_t* slot, bool ours, Work work) {
    std::atomic<bool> holding{false}, done{false};
    std::thread other([&] {
        coop::slot_lock::SlotLock lock;
        const HANDLE raw = ours ? nullptr
                                : ::CreateMutexW(nullptr, FALSE, coop::slot_lock::MutexName(scope, slot).c_str());
        const bool got = ours ? lock.Acquire(scope, slot, 0) : raw && ::WaitForSingleObject(raw, 0) == WAIT_OBJECT_0;
        (got ? holding : done).store(true);
        while (!done.load()) ::Sleep(1);
        if (raw && got) ::ReleaseMutex(raw);
        if (raw) ::CloseHandle(raw);
    });
    while (!holding.load() && !done.load()) ::Sleep(1);
    const bool ran = holding.load();
    if (ran) work();
    done.store(true);
    other.join();
    return ran;
}

// What a counted save froze and could not write.
void Owing(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    const std::string guid = kName.substr(0, 32);
    const std::vector<uint8_t> a{1}, b{2}, c{3};
    const auto holds = [&](const owed::Book& book, const wchar_t* slot, const std::vector<uint8_t>& bytes) {
        const std::vector<uint8_t>* const found = book.Find(slot, guid);
        return found && *found == bytes;
    };
    {
        owed::Book book;
        book.Freeze(L"A", 1, guid, a, "n");
        book.Adopt(L"B", 2);  // another world is loaded
        check(holds(book, L"a", a) && book.Claim(L"B", 2) == 0 && book.Owes(L"A"),
              "what is owed to a save does not last past the load of another");
        check(book.Claim(L"A", 1) == 0 && book.Claim(L"A", 2) == 1 && book.Empty(),
              "a save of another world to the name does not end what was owed there");
    }
    {
        owed::Book book;
        book.Freeze(L"A", 1, guid, a, "n");
        book.Adopt(L"A", 2);  // the file is loaded again
        check(book.Claim(L"A", 2) == 0 && holds(book, L"A", a), "what is owed to the loaded file is not its world's own");
        check(book.Forget(L"A") == 1 && book.Empty(), "a new save does not end what a deleted one was owed");
    }
    {
        owed::Book book;
        book.Freeze(L"B", 1, guid, a, "n");
        book.Freeze(L"A", 1, guid, b, "n");
        book.Carry(L"A", L"B", 1);
        check(holds(book, L"B", b) && holds(book, L"A", b), "newer bytes are not carried to the next save, or move there");
        book.Freeze(L"B", 1, guid, c, "n");
        book.Carry(L"A", L"B", 1);
        check(holds(book, L"B", c), "carried bytes replace newer ones");
    }
    {
        owed::Book book;
        book.Freeze(L"A", 1, guid, a, "n");
        book.Carry(L"A", L"B", 2);
        check(!book.Owes(L"B") && book.Owes(L"A"), "bytes another world froze are carried to this world's save");
    }
    {
        Case k = Make(root, L"owed-behind");
        k.PutRecord(L"s1", "state=behind\nfrom=s0\ncut=1\nadopt=0\n");
        owed::Book book;
        book.Freeze(L"s1", 1, guid, a, "n");
        check(book.Drain(k.at, L"s1") == 0 && book.Owes(L"s1"), "profiles are written into a folder left behind");
        k.PutRecord(L"s1", "state=whole\ncut=1\n");
        std::vector<uint8_t> back;
        check(book.Drain(k.at, L"s1") == 1 && book.Empty() && files::ParseBlobFile(k.Slot(L"s1") / kGuidFile, back) &&
                  back == a && k.Look(L"s1").record.cut != "1",
              "what is owed is not written under a new id of the folder");
    }
    {
        Case k = Make(root, L"owed-held");
        k.PutRecord(L"s1", "state=whole\ncut=1\n");
        k.PutSet(L"s1", files::FileText(a, "n").c_str());
        owed::Book book;
        book.Freeze(L"s1", 1, guid, b, "n");
        const HANDLE held = Hold(k.Slot(L"s1") / kGuidFile, FILE_SHARE_READ);
        std::vector<uint8_t> back;
        check(held != INVALID_HANDLE_VALUE && book.Drain(k.at, L"s1") == 0 && holds(book, L"s1", b),
              "a write that failed is not owed any more");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
        check(book.Drain(k.at, L"s1") == 1 && book.Empty() && files::ParseBlobFile(k.Slot(L"s1") / kGuidFile, back) &&
                  back == b,
              "a write that failed is not made again");
    }
    {
        // The host's count goes with the bytes it was frozen beside, into the file and back; a file written without one has none.
        Case k = Make(root, L"owed-money");
        k.PutRecord(L"s1", "state=whole\ncut=1\n");
        const fs::path file = k.Slot(L"s1") / kGuidFile;
        std::vector<uint8_t> back;
        std::optional<std::string> money;
        const auto reads = [&](const std::vector<uint8_t>& blob) {
            return files::ReadBlobFile(file, back, &money) == files::Read::Ok && back == blob;
        };
        owed::Book book;
        book.Freeze(L"s1", 1, guid, a, "n", std::string("pmoney_c_1:2"));
        const std::optional<std::string>* const owed = book.FindMoney(L"s1", guid);
        check(owed && *owed == std::string("pmoney_c_1:2"), "the count is not owed beside the bytes");
        check(book.Drain(k.at, L"s1") == 1 && reads(a) && money == std::string("pmoney_c_1:2"),
              "the count is not written beside the blob");
        book.Freeze(L"s1", 1, guid, b, "n", std::string());
        check(book.Drain(k.at, L"s1") == 1 && reads(b) && money && money->empty(), "an empty count does not read back as one");
        book.Freeze(L"s1", 1, guid, c, "n");
        check(book.Drain(k.at, L"s1") == 1 && reads(c) && !money, "a file written with no count reads one");
    }
    {
        Case k = Make(root, L"owed-retry");
        owed::Now now;
        now.live = L"s1";
        now.lockScope = L"selftest.owed." + std::to_wstring(::GetCurrentProcessId()) + L".";
        owed::Book book;
        book.Freeze(L"s1", 1, guid, a, "n");
        book.Freeze(L"s2", 1, guid, a, "n");
        const bool foreign = WhileHeld(now.lockScope, L"s2", /*ours=*/false, [&] {
            const owed::Retried done = book.Retry(k.at, now);
            check(done.written == 0 && done.ended == 1 && book.Owes(L"s1") && !book.Owes(L"s2") && k.All().empty(),
                  "a save another game holds is written, or the live world's before its set stands");
        });
        check(foreign, "the lock of a save could not be held as another game holds it");
        now.ready = true;
        check(book.Retry(k.at, now).written == 1 && book.Empty() && k.KindOf(L"s1") == Kind::Whole,
              "the live world's owed bytes are not written once its set stands");
        book.Freeze(L"s3", 1, guid, a, "n");
        const bool hosted = WhileHeld(now.lockScope, L"s3", /*ours=*/true, [&] {
            check(book.Retry(k.at, now).written == 1 && book.Empty(), "the hosted save's own lock ends what is owed there");
        });
        check(hosted, "the lock of a save could not be held as the hosted session holds it");
    }
}

// What a backup takes of the stored sets: the hosted save's and its main save's, profiles and records.
void BackingUp(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    Case c = Make(root, L"backup-sets");
    c.PutRecord(L"s", "state=whole\ncut=1\n");
    c.PutSet(L"s", "main");
    c.PutSet(L"s_SUB_1", "quick");
    std::vector<SetFiles> taken;
    check(sets::ForBackup(c.at, L"s_SUB_1", taken) && taken.size() == 2 && taken[0].slot == L"s_SUB_1" &&
              taken[0].files.size() == 1 && taken[1].slot == L"s" && taken[1].files.size() == 2,
          "a backup does not take the hosted save's set and its main save's, profiles and record");
    check(sets::ForBackup(c.at, L"none", taken) && taken.empty(), "a save without a set gives a backup something");
    const HANDLE held = Hold(c.Slot(L"s"), 0);
    check(held != INVALID_HANDLE_VALUE && !sets::ForBackup(c.at, L"s", taken),
          "a folder of stored inventories that cannot be listed is said to be whole");
    if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
}

// An old profile's copy into a place that cannot be written says so and leaves nothing behind.
void KeepingFails(const fs::path& root, int& passed, int& total) {
    Case c = Make(root, L"keep-unwritable");
    Put(c.Slot(L"s"), "a file where the folder of the set would be");
    const std::vector<uint8_t> blob{1};
    fs::path kept;
    std::string why, there;
    const files::Keep done = files::KeepOriginalIn(c.Slot(L"s"), kName.substr(0, 32), files::FileText(blob, "n"), blob,
                                                   kept, why);
    std::error_code ec;
    const auto entries = std::distance(fs::directory_iterator(c.at.folder, ec), fs::directory_iterator());
    Verdict(done == files::Keep::Failed && !why.empty() && !ec && entries == 1 && files::Slurp(c.Slot(L"s"), there) &&
                there == "a file where the folder of the set would be",
            "a copy that could not be made is not said, or leaves something behind", passed, total);
}

}  // namespace

bool RunSetSelftest() {
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("player_profile selftest: skipped -- no data folder");
        return true;
    }
    const fs::path root = scratch::Make(dataDir, L"multivoid.selftest-sets.");
    int total = 0, passed = 0;
    Following(root, passed, total);
    Duplicating(root, passed, total);
    Reading(root, passed, total);
    Loading(root, passed, total);
    Saving(root, passed, total);
    Owing(root, passed, total);
    BackingUp(root, passed, total);
    KeepingFails(root, passed, total);
    selftest::Worlds(root, passed, total);
    std::error_code ec;
    fs::remove_all(root, ec);
    if (passed == total) UE_LOGI("player_profile selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("player_profile selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::player_profile_store
