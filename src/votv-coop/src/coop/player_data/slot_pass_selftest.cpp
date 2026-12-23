// coop/player_data/slot_pass_selftest.cpp -- the boot selftest of the pass (coop/player_data/slot_pass.h):
// on scratch folders of made-up files, with a latch and lock names of its own. A second drive is stood in
// for by a seam that refuses the first rename the way Windows does across drives.

#include "coop/player_data/slot_pass.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace coop::player_data {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kScratchPrefix = L"multivoid.selftest-slotpass.";

// Scratch folders of runs that are gone (a kill inside a selftest) are removed whole.
void SweepDeadScratch(const std::wstring& dir) {
    const std::wstring prefix = kScratchPrefix;
    WIN32_FIND_DATAW fd{};
    HANDLE h = ::FindFirstFileW((dir + L"\\" + prefix + L"*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        const std::wstring digits = std::wstring(fd.cFileName).substr(prefix.size());
        if (digits.empty() || digits.size() > 10 || digits.find_first_not_of(L"0123456789") != std::wstring::npos)
            continue;
        if (atomic_file::ProcessRunning(static_cast<unsigned long>(std::stoull(digits)))) continue;
        std::error_code ec;
        fs::remove_all(fs::path(dir) / fd.cFileName, ec);
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
}

// The made-up profile files of the cases.
bool IsMadeUpProfile(const fs::path& file) { return file.extension() == L".json"; }

void Put(const fs::path& file, const char* text) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary);
    out << text;
}

// Every file under `root` as `path=bytes`, sorted; a kept folder's time stamp is cut off its name.
std::vector<std::string> Tree(const fs::path& root) {
    std::vector<std::string> found;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code fec;
        if (!it->is_regular_file(fec)) continue;
        std::string name = it->path().lexically_relative(root).generic_string();
        const std::string mark = ".kept-";
        const size_t kept = name.find(mark);
        if (kept != std::string::npos) name.erase(kept + mark.size(), name.find('/', kept) - kept - mark.size());
        std::ifstream in(it->path(), std::ios::binary);
        name += "=" + std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        found.push_back(std::move(name));
    }
    std::sort(found.begin(), found.end());
    return found;
}

struct Case {
    fs::path root;
    PassInput input;
    fs::path Old(const wchar_t* rel) const { return root / L"old" / rel; }
    fs::path New(const wchar_t* rel) const { return root / L"new" / rel; }
};

Case Make(const fs::path& scratch, const wchar_t* name) {
    Case c;
    c.root = scratch / name;
    c.input.items = {MoveItem{L"slots", c.Old(L"slots"), c.New(L"slots"), true, &IsMadeUpProfile, nullptr}};
    c.input.savesDir = c.root / L"saves";
    c.input.lockScope = L"selftest." + std::to_wstring(::GetCurrentProcessId()) + L"." + name + L".";
    c.input.quiet = true;
    for (const wchar_t* sav : {L"saves/s1.sav", L"saves/s2.sav", L"saves/s3.sav"}) Put(c.root / sav, "save");
    return c;
}

// Refuses the rename of anything under the old place into the new one, as Windows does across drives.
void OtherDrive(Case& c) {
    const std::wstring old = c.Old(L"").native(), there = c.New(L"").native();
    c.input.seams.rename = [old, there](const fs::path& from, const fs::path& to) -> unsigned long {
        if (from.native().compare(0, old.size(), old) == 0 && to.native().compare(0, there.size(), there) == 0)
            return ERROR_NOT_SAME_DEVICE;
        return RenameThrough(from, to);
    };
}

bool Run(Case& c) {
    Latch latch;
    RunPass(c.input, latch);
    return latch.Settled();
}

}  // namespace

bool RunPassSelftest() {
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("player_data selftest: skipped -- no data folder");
        return true;
    }
    SweepDeadScratch(dataDir);
    const fs::path scratch = fs::path(dataDir) / (std::wstring(kScratchPrefix) + std::to_wstring(::GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(scratch, ec);
    int total = 0, passed = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++passed;
        else UE_LOGE("player_data selftest FAIL: %s", what);
    };
    using Files = std::vector<std::string>;
    {
        Case c = Make(scratch, L"three");
        for (const wchar_t* f : {L"slots/s1/a.json", L"slots/s2/a.json", L"slots/s3/a.json", L"slots/s4/a.json"})
            Put(c.Old(f), "p");
        Put(c.Old(L"slots/s1/a.json"), "not a profile at all");
        fs::create_directories(c.New(L"slots/s2"), ec);
        check(Run(c) && Tree(c.Old(L"slots")) == Files{"s4/a.json=p"} &&
                  Tree(c.New(L"slots")) == Files{"s1/a.json=not a profile at all", "s2/a.json=p", "s3/a.json=p"},
              "three slots with saves move, the fourth stays, an unreadable file moves as it is");
    }
    {
        Case c = Make(scratch, L"drive");
        OtherDrive(c);
        Put(c.Old(L"slots/s1/a.json"), "half a file");
        Put(c.Old(L"slots/s1/a.json.unread-1"), "u");
        const Files both{"s1/a.json.unread-1=u", "s1/a.json=half a file"};
        const Files moved{"s1.moved/a.json.unread-1=u", "s1.moved/a.json=half a file"};
        check(Run(c) && Tree(c.New(L"slots")) == both && Tree(c.Old(L"slots")) == moved,
              "across drives the copy stands new and the source waits");
        check(Run(c) && Tree(c.New(L"slots")) == both && Tree(c.Old(L"slots")).empty(),
              "a later start removes the moved copy");
    }
    {
        Case c = Make(scratch, L"half");
        OtherDrive(c);
        Put(c.Old(L"slots/s1/a.json"), "whole");
        c.input.seams.after = [](char done, const fs::path& at) {
            if (done == 'a') Put(at / L"a.json", "cut");
        };
        check(Run(c) && !fs::exists(c.New(L"slots/s1"), ec) && Tree(c.Old(L"slots")) == Files{"s1/a.json=whole"},
              "a copy that differs never becomes the new folder");
    }
    {
        Case c = Make(scratch, L"leftover");
        OtherDrive(c);
        Put(c.Old(L"slots/s1/a.json"), "p");
        Put(c.New(L"slots/s1.moving-4294967295/a.json"), "p");
        check(Run(c) && Tree(c.New(L"slots")) == Files{"s1/a.json=p"}, "a dead game's half move is cleared first");
    }
    {
        Case c = Make(scratch, L"both");
        Put(c.Old(L"slots/s1/a.json"), "older");
        Put(c.New(L"slots/s1/a.json"), "newer");
        check(Run(c) && Tree(c.New(L"slots")) == Files{"s1/a.json=newer"} &&
                  Tree(c.Old(L"slots")) == Files{"s1.kept-/a.json=older"},
              "where both hold profiles the new one wins and the old one is kept");
    }
    {
        Case c = Make(scratch, L"stranded");
        Put(c.Old(L"slots/s1/a.json"), "p");
        Put(c.New(L"slots/s1/a.json"), "p");
        check(Run(c) && Tree(c.Old(L"slots")) == Files{"s1.moved/a.json=p"},
              "a source left beside its whole copy is renamed moved");
    }
    {
        Case c = Make(scratch, L"same");
        c.input.items[0].newPlace = c.Old(L"slots");
        Put(c.Old(L"slots/s1/a.json"), "p");
        check(Run(c) && Tree(c.Old(L"slots")) == Files{"s1/a.json=p"}, "one folder under both names moves nothing");
    }
    {
        Case c = Make(scratch, L"throws");
        Put(c.Old(L"slots/s1/a.json"), "p");
        c.input.seams.rename = [](const fs::path&, const fs::path&) -> unsigned long {
            throw std::runtime_error("selftest");
        };
        check(Run(c) && Tree(c.Old(L"slots")) == Files{"s1/a.json=p"}, "an exception publishes the latch");
    }
    {
        Case c = Make(scratch, L"file");
        OtherDrive(c);
        c.input.items = {MoveItem{L"one", c.Old(L"one.txt"), c.New(L"one.txt"), false, nullptr, nullptr}};
        Put(c.Old(L"one.txt"), "f");
        check(Run(c) && Tree(c.root / L"new") == Files{"one.txt=f"} && Tree(c.root / L"old") == Files{"one.txt.moved=f"},
              "a row that is one file moves");
    }
    {
        Case c = Make(scratch, L"root");
        const fs::path old = c.Old(L"s"), there = c.New(L"s");
        const bool neither = RootRule(old, there, &IsMadeUpProfile) == there;
        Put(old / L"a.json", "p");
        const bool oldOnly = RootRule(old, there, &IsMadeUpProfile) == old;
        Put(there / L"a.json", "p");
        check(neither && oldOnly && RootRule(old, there, &IsMadeUpProfile) == there, "the root rule");
    }
    fs::remove_all(scratch, ec);
    if (passed == total) UE_LOGI("player_data selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("player_data selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::player_data
