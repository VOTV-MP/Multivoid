// coop/player/player_profile_store_selftest.cpp -- the boot selftest of a set meeting a save name again
// (player_profile_sets.h), on scratch folders of made-up files and lock names of its own. No real set is
// read and the store's own state is not touched.

#include "coop/player/player_profile_store.h"

#include "coop/player_data/scratch_tree.h"
#include "coop/player_data/slot_lock.h"
#include "player_profile_sets.h"  // co-located: Follow and Forget on named places
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <atomic>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace coop::player_profile_store {
namespace {

namespace fs = std::filesystem;
namespace PD = coop::player_data;

using PD::scratch::Put;
using PD::scratch::Tree;
using Files = std::vector<std::string>;

// A profile's name is 32 hex digits; its bytes here are any text, which is copied as it is.
constexpr const wchar_t* kGuidFile = L"0123456789abcdef0123456789abcdef.json";
const std::string kName = "0123456789abcdef0123456789abcdef.json";

struct Case {
    fs::path root;
    sets::Places at;
    fs::path Old(const wchar_t* slot) const { return root / L"old" / slot; }
    fs::path New(const wchar_t* slot) const { return root / L"new" / slot; }
    void PutOld(const wchar_t* slot, const char* text) const { Put(Old(slot) / kGuidFile, text); }
    void PutNew(const wchar_t* slot, const char* text) const { Put(New(slot) / kGuidFile, text); }
    Files OldTree() const { return Tree(root / L"old"); }
    Files NewTree() const { return Tree(root / L"new"); }
};

// The live row's own tests, on two scratch places.
Case Make(const fs::path& scratch, const wchar_t* name) {
    Case c;
    c.root = scratch / name;
    c.at.row = MoveRow();
    c.at.row.oldPlace = c.root / L"old";
    c.at.row.newPlace = c.root / L"new";
    c.at.lockScope = L"selftest.set." + std::to_wstring(::GetCurrentProcessId()) + L"." + name + L".";
    c.at.quiet = true;
    return c;
}

// Every rename is refused, as by a program holding a file of the folder.
void Held(Case& c) {
    c.at.seams.rename = [](const fs::path&, const fs::path&) -> unsigned long { return ERROR_SHARING_VIOLATION; };
}

// Forget while another thread holds the name, as another game that hosts it does.
size_t ForgetHeld(Case& c, const wchar_t* slot) {
    std::atomic<bool> holding{false}, done{false};
    std::thread other([&] {
        PD::SlotLock lock;
        if (lock.Acquire(c.at.lockScope, slot, 0)) holding.store(true);
        else done.store(true);
        while (!done.load()) ::Sleep(1);
    });
    while (!holding.load() && !done.load()) ::Sleep(1);
    const size_t removed = holding.load() ? sets::Forget(c.at, slot, 0) : static_cast<size_t>(-1);
    done.store(true);
    other.join();
    return removed;
}

}  // namespace

bool RunSetSelftest() {
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("player_profile selftest: skipped -- no data folder");
        return true;
    }
    const fs::path scratch = PD::scratch::Make(dataDir, L"multivoid.selftest-sets.");
    std::error_code ec;
    int total = 0, passed = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++passed;
        else UE_LOGE("player_profile selftest FAIL: %s", what);
    };
    {
        Case c = Make(scratch, L"reused");
        c.PutNew(L"M", "live");
        c.PutOld(L"M_SUB_0", "stranger");
        check(sets::Follow(c.at, L"M", L"M_SUB_0") && c.OldTree().empty() &&
                  c.NewTree() == Files{"M/" + kName + "=live", "M_SUB_0.kept-/" + kName + "=stranger",
                                       "M_SUB_0/" + kName + "=live"} &&
                  sets::Dir(c.at, L"M_SUB_0") == c.New(L"M_SUB_0"),
              "a reused save name takes the set in the player data folder and the old one goes aside");
    }
    {
        Case c = Make(scratch, L"empty");
        c.PutOld(L"s2", "stranger");
        check(sets::Follow(c.at, L"s1", L"s2") && c.OldTree().empty() &&
                  c.NewTree() == Files{"s2.kept-/" + kName + "=stranger"} && sets::Dir(c.at, L"s2") == c.New(L"s2"),
              "with no profile to copy the old set of the name still goes aside");
    }
    {
        Case c = Make(scratch, L"marked");
        Held(c);
        c.PutOld(L"s2", "stranger");
        const bool followed = sets::Follow(c.at, L"s1", L"s2");
        check(followed && c.OldTree() == Files{"s2/" + kName + "=stranger"} && c.NewTree() == Files{"s2/.settled=settled\n"} &&
                  sets::Dir(c.at, L"s2") == c.New(L"s2"),
              "an old set that cannot go aside does not come back under an empty set");
        sets::Forget(c.at, L"s2", 0);
        check(!fs::exists(c.New(L"s2"), ec), "a new save under a marked name takes the mark and its folder");
    }
    {
        Case c = Make(scratch, L"held-full");
        Held(c);
        c.PutNew(L"s1", "live");
        c.PutOld(L"s2", "stranger");
        check(sets::Follow(c.at, L"s1", L"s2") && c.OldTree() == Files{"s2/" + kName + "=stranger"} &&
                  c.NewTree() == Files{"s1/" + kName + "=live", "s2/" + kName + "=live"} &&
                  sets::Dir(c.at, L"s2") == c.New(L"s2"),
              "an old set that cannot go aside is left, and the live set wins");
    }
    {
        Case c = Make(scratch, L"across");
        c.at.seams = PD::scratch::OtherDrive(c.at.row.oldPlace, c.at.row.newPlace);
        c.PutNew(L"s1", "live");
        c.PutOld(L"s2", "stranger");
        check(sets::Follow(c.at, L"s1", L"s2") && c.OldTree() == Files{"s2.moved/" + kName + "=stranger"} &&
                  c.NewTree() == Files{"s1/" + kName + "=live", "s2.kept-/" + kName + "=stranger",
                                       "s2/" + kName + "=live"},
              "across drives the old set of the name is copied aside and its source waits");
    }
    {
        Case c = Make(scratch, L"one-place");
        c.at.row.newPlace = c.at.row.oldPlace;
        c.PutOld(L"s1", "live");
        check(sets::Follow(c.at, L"s1", L"s2") &&
                  c.OldTree() == Files{"s1/" + kName + "=live", "s2/" + kName + "=live"},
              "with both places one folder nothing goes aside");
    }
    {
        Case c = Make(scratch, L"new-save");
        c.PutOld(L"s1", "older");
        c.PutNew(L"s1", "newer");
        check(sets::Forget(c.at, L"s1", 0) == 2 && c.OldTree().empty() && c.NewTree().empty(),
              "a new save clears its name at both places");
    }
    {
        Case c = Make(scratch, L"hosted-elsewhere");
        c.PutOld(L"s1", "older");
        c.PutNew(L"s1", "newer");
        check(ForgetHeld(c, L"s1") == 0 && c.OldTree().empty() &&
                  c.NewTree() == Files{"s1.kept-/" + kName + "=newer", "s1.kept-/" + kName + "=older"} &&
                  sets::Dir(c.at, L"s1") == c.New(L"s1"),
              "a name held elsewhere loses no file: both folders go aside");
    }
    {
        Case c = Make(scratch, L"held-stuck");
        // Only what stands under the mod's folder refuses to move.
        c.at.seams.rename = [old = c.at.row.oldPlace.native()](const fs::path& a, const fs::path& b) -> unsigned long {
            if (a.native().compare(0, old.size(), old) == 0) return ERROR_SHARING_VIOLATION;
            return PD::RenameThrough(a, b);
        };
        c.PutOld(L"s1", "older");
        check(ForgetHeld(c, L"s1") == 0 && c.OldTree() == Files{"s1/" + kName + "=older"} &&
                  c.NewTree() == Files{"s1/.settled=settled\n"} && sets::Dir(c.at, L"s1") == c.New(L"s1"),
              "an old set stuck while the name is held elsewhere is read by the new save");
        Case both = Make(scratch, L"held-both");
        Held(both);
        both.PutOld(L"s1", "older");
        both.PutNew(L"s1", "newer");
        check(ForgetHeld(both, L"s1") == 0 && both.NewTree() == Files{"s1/" + kName + "=newer"},
              "a set that could not leave the player data folder is marked over");
    }
    // Profiles set aside as unreadable, both name forms: they go where the set goes and are no set.
    const std::string unread = kName + ".unread-100", bak = kName + ".bak.unread-100";
    const auto move = [](const Case& c) { PD::MoveUnit(c.at.row, c.Old(L"s1"), c.New(L"s1"), c.at.seams, true); };
    {
        Case c = Make(scratch, L"unread-only");
        Put(c.Old(L"s1") / unread, "u");
        Put(c.Old(L"s1") / bak, "b");
        move(c);
        check(c.OldTree().empty() && c.NewTree() == Files{"s1/" + bak + "=b", "s1/" + unread + "=u"},
              "a folder of unread files alone does not move whole");
    }
    {
        Case c = Make(scratch, L"unread-beside");
        c.PutOld(L"s1", "live");
        Put(c.Old(L"s1") / unread, "u");
        move(c);
        check(c.OldTree().empty() && c.NewTree() == Files{"s1/" + unread + "=u", "s1/" + kName + "=live"},
              "a set and its unread file do not move together");
    }
    {
        Case c = Make(scratch, L"unread-new");
        c.PutOld(L"s1", "live");
        Put(c.New(L"s1") / unread, "u");
        const bool old = sets::Dir(c.at, L"s1") == c.Old(L"s1");
        move(c);
        check(old && c.NewTree() == Files{"s1.kept-/" + unread + "=u", "s1/" + kName + "=live"},
              "unread files in the player data folder count as a set there");
    }
    {
        Case c = Make(scratch, L"unread-old");
        Put(c.Old(L"s1") / bak, "b");
        c.PutNew(L"s1", "newer");
        move(c);
        check(c.OldTree().empty() && c.NewTree() == Files{"s1.kept-/" + bak + "=b", "s1/" + kName + "=newer"},
              "an unread file beside a set in use does not leave the mod's folder");
    }
    {
        Case c = Make(scratch, L"unread-follow");
        c.PutNew(L"s1", "live");
        Put(c.New(L"s1") / unread, "mine");
        Put(c.New(L"s1") / bak, "mine-bak");
        Put(c.New(L"s2") / unread, "theirs");
        check(sets::Follow(c.at, L"s1", L"s2") &&
                  c.NewTree() == Files{"s1/" + bak + "=mine-bak", "s1/" + unread + "=mine", "s1/" + kName + "=live",
                                       "s2/" + bak + "=mine-bak", "s2/" + unread + "=theirs", "s2/" + kName + "=live"},
              "a followed save loses an unread file, or writes over one");
    }
    {
        Case c = Make(scratch, L"unread-marked");
        Held(c);
        Put(c.New(L"s1") / unread, "u");
        c.PutOld(L"s2", "stranger");
        check(sets::Follow(c.at, L"s1", L"s2") && sets::Dir(c.at, L"s2") == c.New(L"s2"),
              "with only an unread file to copy the old set of the name comes back");
    }
    {
        Case c = Make(scratch, L"unread-forget");
        c.PutOld(L"s1", "older");
        Put(c.Old(L"s1") / unread, "u");
        c.PutNew(L"s1", "newer");
        check(sets::Forget(c.at, L"s1", 0) == 2 && c.OldTree() == Files{"s1/" + unread + "=u"} &&
                  c.NewTree().empty() && sets::Dir(c.at, L"s1") == c.New(L"s1"),
              "a new save deletes an unread file, or reads it");
    }
    fs::remove_all(scratch, ec);
    if (passed == total) UE_LOGI("player_profile selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("player_profile selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::player_profile_store
