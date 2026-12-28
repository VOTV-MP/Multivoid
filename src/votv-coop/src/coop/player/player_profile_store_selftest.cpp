// coop/player/player_profile_store_selftest.cpp -- the boot selftest of a set meeting a save name again
// (player_profile_sets.h), on scratch folders of made-up files and lock names of its own. No real set is
// read and the store's own state is not touched.

#include "coop/player/player_profile_store.h"

#include "coop/atomic_file/scratch_tree.h"
#include "coop/save/slot_lock.h"
#include "player_profile_sets.h"  // co-located: Follow and Forget on a named folder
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
namespace scratch = coop::atomic_file::scratch;

using scratch::Put;
using scratch::Tree;
using Files = std::vector<std::string>;

// A profile's name is 32 hex digits; its bytes here are any text, which is copied as it is.
constexpr const wchar_t* kGuidFile = L"0123456789abcdef0123456789abcdef.json";
const std::string kName = "0123456789abcdef0123456789abcdef.json";

struct Case {
    sets::Slots at;
    fs::path Slot(const wchar_t* slot) const { return at.folder / slot; }
    void PutSet(const wchar_t* slot, const char* text) const { Put(Slot(slot) / kGuidFile, text); }
    Files All() const { return Tree(at.folder); }
};

Case Make(const fs::path& root, const wchar_t* name) {
    Case c;
    c.at.folder = root / name;
    c.at.lockScope = L"selftest.set." + std::to_wstring(::GetCurrentProcessId()) + L"." + name + L".";
    c.at.quiet = true;
    return c;
}

// Forget while another thread holds the name, as another game that hosts it does.
size_t ForgetHeld(Case& c, const wchar_t* slot) {
    std::atomic<bool> holding{false}, done{false};
    std::thread other([&] {
        coop::slot_lock::SlotLock lock;
        if (lock.Acquire(c.at.lockScope, slot, 0)) holding.store(true);
        else done.store(true);
        while (!done.load()) ::Sleep(1);
    });
    while (!holding.load() && !done.load()) ::Sleep(1);
    const size_t removed = holding.load() ? sets::Forget(c.at, slot) : static_cast<size_t>(-1);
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
    const fs::path root = scratch::Make(dataDir, L"multivoid.selftest-sets.");
    std::error_code ec;
    int total = 0, passed = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++passed;
        else UE_LOGE("player_profile selftest FAIL: %s", what);
    };
    {
        Case c = Make(root, L"reused");
        c.PutSet(L"M", "live");
        c.PutSet(L"M_SUB_0", "stranger");
        check(sets::Follow(c.at, L"M", L"M_SUB_0") &&
                  c.All() == Files{"M/" + kName + "=live", "M_SUB_0/" + kName + "=live"},
              "a reused save name does not take the followed set in place of the old one");
    }
    {
        Case c = Make(root, L"empty");
        c.PutSet(L"s2", "stranger");
        check(sets::Follow(c.at, L"s1", L"s2") && c.All().empty(),
              "with no profile to copy the old set of the name stays");
    }
    {
        Case c = Make(root, L"unknown");
        c.PutSet(L"s2", "there");
        check(sets::Follow(c.at, L"", L"s2") && c.All() == Files{"s2/" + kName + "=there"},
              "with no known slot the set of the written file is not taken as it stands");
    }
    {
        Case c = Make(root, L"new-save");
        c.PutSet(L"s1", "older");
        check(sets::Forget(c.at, L"s1") == 1 && c.All().empty(), "a new save does not clear its name");
    }
    {
        Case c = Make(root, L"hosted-elsewhere");
        c.PutSet(L"s1", "older");
        check(ForgetHeld(c, L"s1") == 0 && c.All() == Files{"s1.kept-/" + kName + "=older"},
              "a name held elsewhere loses a file, or its set stays under the name");
    }
    {
        Case c = Make(root, L"awards");
        c.PutSet(L"s1", "live");
        Put(c.Slot(L"s1") / "awards.txt", "a:one");
        Put(c.Slot(L"s2") / "awards.txt", "a:stranger");
        check(sets::Follow(c.at, L"s1", L"s2") &&
                  c.All() == Files{"s1/" + kName + "=live", "s1/awards.txt=a:one", "s2/" + kName + "=live", "s2/awards.txt=a:one"},
              "the award record does not go where the profiles go");
        check(sets::Forget(c.at, L"s2") == 2 && c.All() == Files{"s1/" + kName + "=live", "s1/awards.txt=a:one"},
              "a new save keeps a deleted one's award record");
    }
    // Profiles set aside as unreadable, both name forms: they go where the set goes and are no set.
    const std::string unread = kName + ".unread-100", bak = kName + ".bak.unread-100";
    {
        Case c = Make(root, L"unread-follow");
        c.PutSet(L"s1", "live");
        Put(c.Slot(L"s1") / unread, "mine");
        Put(c.Slot(L"s1") / bak, "mine-bak");
        Put(c.Slot(L"s2") / unread, "theirs");
        check(sets::Follow(c.at, L"s1", L"s2") &&
                  c.All() == Files{"s1/" + bak + "=mine-bak", "s1/" + unread + "=mine", "s1/" + kName + "=live",
                                   "s2/" + bak + "=mine-bak", "s2/" + unread + "=theirs", "s2/" + kName + "=live"},
              "a followed save loses an unread file, or writes over one");
    }
    {
        Case c = Make(root, L"unread-forget");
        c.PutSet(L"s1", "older");
        Put(c.Slot(L"s1") / unread, "u");
        check(sets::Forget(c.at, L"s1") == 1 && c.All() == Files{"s1/" + unread + "=u"},
              "a new save deletes an unread file");
    }
    {
        // A file another program holds: it cannot be removed, and its folder cannot be renamed.
        Case c = Make(root, L"stuck");
        c.PutSet(L"s1", "older");
        const HANDLE held = ::CreateFileW((c.Slot(L"s1") / kGuidFile).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        const Files old{"s1/" + kName + "=older"};
        check(held != INVALID_HANDLE_VALUE && sets::Forget(c.at, L"s1") == 0 && sets::LeftAlone(c.at, L"s1") &&
                  sets::Dir(c.at, L"s1").empty(),
              "a set a new save cannot delete is still read under its name");
        check(ForgetHeld(c, L"s1") == 0 && sets::LeftAlone(c.at, L"s1") && c.All() == old,
              "a set a new save cannot set aside is still read under its name");
        check(sets::Follow(c.at, L"s1", L"s2") && c.All() == old && !sets::Follow(c.at, L"s2", L"s1"),
              "a folder left alone is copied from or written into");
        if (held != INVALID_HANDLE_VALUE) ::CloseHandle(held);
        check(sets::Forget(c.at, L"s1") == 1 && !sets::LeftAlone(c.at, L"s1") && c.All().empty(),
              "a later new save does not clear a folder left alone");
    }
    fs::remove_all(root, ec);
    if (passed == total) UE_LOGI("player_profile selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("player_profile selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::player_profile_store
