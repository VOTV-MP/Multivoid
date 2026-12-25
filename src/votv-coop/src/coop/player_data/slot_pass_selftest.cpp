// coop/player_data/slot_pass_selftest.cpp -- the boot selftest of the pass (coop/player_data/slot_pass.h):
// on scratch folders of made-up files, with a latch and lock names of its own. A second drive is stood in
// for by a seam that refuses the first rename the way Windows does across drives. The launch parameter that
// names a second player (coop/player_data/folder_settle.h) is judged here too, on made-up command lines.

#include "coop/player_data/slot_pass.h"

#include "coop/player_data/folder_settle.h"
#include "coop/player_data/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace coop::player_data {
namespace {

namespace fs = std::filesystem;

using scratch::Put;
using scratch::Tree;

// The made-up profile files of the cases.
bool IsMadeUpProfile(const fs::path& file) { return file.extension() == L".json"; }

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

void OtherDrive(Case& c) { c.input.seams = scratch::OtherDrive(c.Old(L""), c.New(L"")); }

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
    const fs::path scratch = scratch::Make(dataDir, L"multivoid.selftest-slotpass.");
    std::error_code ec;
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
        check(Run(c) && Tree(c.New(L"slots")) == Files{"s1.kept-/a.json=older", "s1/a.json=newer"} &&
                  Tree(c.Old(L"slots")).empty(),
              "where both hold profiles the new one wins and the old one is kept beside it");
    }
    {
        Case c = Make(scratch, L"both-across");
        OtherDrive(c);
        Put(c.Old(L"slots/s1/a.json"), "older");
        Put(c.New(L"slots/s1/a.json"), "newer");
        check(Run(c) && Tree(c.New(L"slots")) == Files{"s1.kept-/a.json=older", "s1/a.json=newer"} &&
                  Tree(c.Old(L"slots")) == Files{"s1.moved/a.json=older"},
              "across drives the old set is copied beside the new one and its source waits");
    }
    {
        Case c = Make(scratch, L"both-held");
        const std::wstring there = c.New(L"").native();
        c.input.seams.rename = [there](const fs::path& from, const fs::path& to) -> unsigned long {
            if (to.native().compare(0, there.size(), there) == 0) return ERROR_SHARING_VIOLATION;
            return RenameThrough(from, to);
        };
        Put(c.Old(L"slots/s1/a.json"), "older");
        Put(c.New(L"slots/s1/a.json"), "newer");
        check(Run(c) && Tree(c.New(L"slots")) == Files{"s1/a.json=newer"} &&
                  Tree(c.Old(L"slots")) == Files{"s1.kept-/a.json=older"},
              "an old set that cannot go to the new place is set aside where it stands");
    }
    {
        Case c = Make(scratch, L"marked");
        Put(c.Old(L"slots/s1/a.json"), "stranger");
        fs::create_directories(c.New(L"slots/s1"), ec);
        check(MarkSettled(c.New(L"slots/s1")) &&
                  RootRule(c.Old(L"slots/s1"), c.New(L"slots/s1"), &IsMadeUpProfile) == c.New(L"slots/s1") && Run(c) &&
                  Tree(c.New(L"slots")) == Files{"s1.kept-/a.json=stranger", "s1/.settled=settled\n"},
              "a marked name never takes the old set back");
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
    {
        const auto named = [](const wchar_t* line, const wchar_t* want, bool wantRefused = false) {
            bool refused = !wantRefused;
            return PlayerNameIn(line, refused) == want && refused == wantRefused;
        };
        check(named(LR"("C:\g\VotV.exe" "--mod-dir" "C:/m" -multivoid-player=2)", L"2") &&
                  named(LR"(VotV.exe "-Multivoid-Player=Two" -x)", L"two") &&
                  named(LR"(VotV.exe -multivoid-player="b7")", L"b7"),
              "a launch parameter names the player");
        check(named(L"VotV.exe -windowed", L"") && named(L"VotV.exe -multivoid-players=2", L"") &&
                  named(L"VotV.exe C:/a-multivoid-player=2", L""),
              "another parameter names nobody");
        check(named(L"VotV.exe -multivoid-player", L"", true) && named(L"VotV.exe -multivoid-player= -x", L"", true) &&
                  named(LR"(VotV.exe -multivoid-player=..\a)", L"", true) &&
                  named(L"VotV.exe -multivoid-player=a.b", L"", true) &&
                  named(L"VotV.exe -multivoid-player=12345678901234567", L"", true),
              "a name that is no plain word is refused");
        check(named(LR"(VotV.exe -multivoid-player="my friend" -x)", L"", true) &&
                  named(LR"(VotV.exe "-multivoid-player=player one")", L"", true) &&
                  named(LR"(VotV.exe -multivoid-player="player two)", L"", true),
              "a quoted name with a space is refused, not cut at the space");
    }
    fs::remove_all(scratch, ec);
    if (passed == total) UE_LOGI("player_data selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("player_data selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::player_data
