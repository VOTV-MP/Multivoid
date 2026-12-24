// coop/player_data/adoption_selftest.cpp -- the boot selftest of the taking over
// (coop/player_data/adoption.h): on scratch folders of made-up files, each case with a second start after it.

#include "coop/player_data/adoption.h"

#include "coop/player_data/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace coop::data_home {
namespace {

namespace fs = std::filesystem;

using coop::player_data::scratch::Put;
using coop::player_data::scratch::Tree;
using Files = std::vector<std::string>;
using Units = std::vector<std::wstring>;

struct Case {
    fs::path root;
    HashFn hash;
    fs::path Old(const wchar_t* rel) const { return root / L"old" / rel; }
    fs::path New(const wchar_t* rel) const { return root / L"new" / rel; }
    Table Start(const Seams& seams = {}) const {
        return Adopt((root / L"old").native(), (root / L"new").native(), hash, seams, true);
    }
    // The mod's folder without the mark.
    Files OldFiles() const {
        Files files = Tree(Old(L""));
        std::erase_if(files, [](const std::string& f) { return f.starts_with("adopted.txt="); });
        return files;
    }
    Files NewFiles() const { return Tree(New(L"")); }
};

Case Make(const fs::path& scratch, const wchar_t* name, HashFn hash) {
    Case c{scratch / name, hash};
    std::error_code ec;
    fs::create_directories(c.New(L""), ec);
    fs::create_directories(c.Old(L""), ec);
    return c;
}

const std::wstring kServer = ServerUnit(L"s1");

// An install of every unit, a server with a folder inside it.
const Files kInstall{"content_servers.txt=c", "multivoid-players.txt=p", "multivoid.ini=i",
                     "multivoid_servers/s1/bans.json=b", "multivoid_servers/s1/permissions/users/u.json=u"};

void PutInstall(const Case& c) {
    Put(c.Old(L"multivoid.ini"), "i");
    Put(c.Old(L"content_servers.txt"), "c");
    Put(c.Old(L"multivoid-players.txt"), "p");
    Put(c.Old(L"multivoid_servers/s1/bans.json"), "b");
    Put(c.Old(L"multivoid_servers/s1/permissions/users/u.json"), "u");
}

bool InData(const Table& t, const std::wstring& unit) {
    const Home h = HomeIn(t, unit);
    return h.folder == t.data && !t.data.empty() && !h.oldCopy;
}

bool Quiet(const Table& t) {
    return t.pending.differ.empty() && t.pending.copiedServers.empty() && t.pending.gone.empty() && t.fromMod.empty();
}

}  // namespace

bool RunSelftest(HashFn hash) {
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("data_home selftest: skipped -- no data folder");
        return true;
    }
    const fs::path scratch = coop::player_data::scratch::Make(dataDir, L"multivoid.selftest-adoption.");
    std::error_code ec;
    int total = 0, passed = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) ++passed;
        else UE_LOGE("data_home selftest FAIL: %s", what);
    };
    {
        const Case c = Make(scratch, L"copy", hash);
        PutInstall(c);
        Table t = c.Start();
        check(c.NewFiles() == kInstall && c.OldFiles() == kInstall && InData(t, kIniUnit) && InData(t, kServer) &&
                  t.pending.copiedServers == Units{kServer} && t.pending.differ.empty(),
              "every unit is copied, a server with its folders, and the old one is left");
        t = c.Start();
        check(c.NewFiles() == kInstall && t.pending.copiedServers == Units{kServer},
              "a server folder not yet told is named again");
        check(Told(t, kServer) && t.pending.copiedServers.empty() && Quiet(c.Start()), "told, it is said no more");
        Put(c.Old(L"multivoid.ini"), "i2");
        t = c.Start();
        check(t.pending.differ == Units{kIniUnit} && InData(t, kIniUnit) && c.NewFiles() == kInstall,
              "an old file changed since is met as new and the data folder's stays");
    }
    {
        const Case c = Make(scratch, L"other", hash);
        Put(c.Old(L"multivoid.ini"), "mine");
        Put(c.New(L"multivoid.ini"), "theirs");
        Table t = c.Start();
        const bool first = t.pending.differ == Units{kIniUnit} && InData(t, kIniUnit);
        t = c.Start();
        check(first && t.pending.differ == Units{kIniUnit} && c.NewFiles() == Files{"multivoid.ini=theirs"} &&
                  c.OldFiles() == Files{"multivoid.ini=mine"},
              "where the data folder holds another, it stays and is told until the notice is closed");
        check(Told(t, kIniUnit) && Quiet(c.Start()), "a closed notice does not come back");
    }
    {
        const Case c = Make(scratch, L"equal", hash);
        Put(c.Old(L"multivoid.ini"), "x");
        Put(c.New(L"multivoid.ini"), "x");
        const bool first = Quiet(c.Start());
        check(first && Quiet(c.Start()) && c.NewFiles() == Files{"multivoid.ini=x"}, "equal bytes say nothing");
    }
    {
        const Case c = Make(scratch, L"same", hash);
        PutInstall(c);
        const Table t = Adopt(c.Old(L"").native(), c.Old(L"").native(), hash, {}, true);
        check(Quiet(t) && InData(t, kIniUnit) && Tree(c.Old(L"")) == kInstall,
              "one folder under both names takes nothing over and writes no mark");
    }
    {
        const Case c = Make(scratch, L"emptied", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        c.Start();
        fs::remove(c.New(L"multivoid.ini"), ec);
        Table t = c.Start();
        const bool first = t.pending.gone == Units{kIniUnit} && InData(t, kIniUnit);
        t = c.Start();
        check(first && t.pending.gone == Units{kIniUnit} && c.NewFiles().empty() &&
                  c.OldFiles() == Files{"multivoid.ini=i"},
              "a line with nothing in the data folder starts fresh and is asked about");
    }
    // A game that ends after each step of a copy, a file's and a server folder's; the next start finishes it.
    for (const bool tree : {false, true}) {
        const wchar_t* file = tree ? L"multivoid_servers/s1/bans.json" : L"multivoid.ini";
        const Files want = tree ? Files{"multivoid_servers/s1/bans.json=b"} : Files{"multivoid.ini=b"};
        for (const char step : {'a', 'c', 'd'}) {
            const std::wstring name = std::wstring(tree ? L"killt-" : L"kill-") + static_cast<wchar_t>(step);
            const Case c = Make(scratch, name.c_str(), hash);
            Put(c.Old(file), "b");
            Seams seams;
            seams.after = [step](char done, const fs::path&) {
                if (done == step) throw std::runtime_error("selftest");
            };
            bool died = false;
            try {
                c.Start(seams);
            } catch (const std::runtime_error&) {
                died = true;
            }
            const Table t = c.Start();
            const bool told = tree ? t.pending.copiedServers == Units{kServer} : Quiet(t);
            check(died && c.NewFiles() == want && c.OldFiles() == want && told && t.pending.differ.empty() &&
                      t.fromMod.empty(),
                  "a game ended during a copy: the next start completes it and leaves no half");
        }
    }
    {
        const Case c = Make(scratch, L"leftover", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        Put(c.New(L"multivoid.ini.adopting-4294967295"), "half");
        Put(c.New(L"multivoid_servers/s9.adopting-4294967295/bans.json"), "half");
        c.Start();
        check(c.NewFiles() == Files{"multivoid.ini=i"}, "a dead game's half copies are removed");
    }
    {
        const Case c = Make(scratch, L"blocked", hash);
        PutInstall(c);
        Put(c.New(L"multivoid.ini/k"), "k");
        Put(c.New(L"multivoid_servers"), "x");
        const Files held{"content_servers.txt=c", "multivoid-players.txt=p", "multivoid.ini/k=k",
                         "multivoid_servers=x"};
        Table t = c.Start();
        const bool first = HomeIn(t, kIniUnit).folder == t.mod && !HomeIn(t, kIniUnit).oldCopy &&
                           HomeIn(t, kServer).folder == t.mod && InData(t, kContentServersUnit) && c.NewFiles() == held;
        t = c.Start();
        check(first && HomeIn(t, kIniUnit).folder == t.mod && c.NewFiles() == held && c.OldFiles() == kInstall,
              "what cannot be made in the data folder is used where it is, and nothing is made there");
        fs::remove_all(c.New(L"multivoid.ini"), ec);
        fs::remove(c.New(L"multivoid_servers"), ec);
        t = c.Start();
        check(c.NewFiles() == kInstall && InData(t, kIniUnit) && InData(t, kServer), "freed, the next start takes it");
    }
    {
        const Case c = Make(scratch, L"unusable", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        c.Start();
        Put(c.Old(L"content_servers.txt"), "c");
        const Table t = Adopt(c.Old(L"").native(), std::wstring(), hash, {}, true);
        check(t.pending.unusable && HomeIn(t, kIniUnit).folder == t.mod && HomeIn(t, kIniUnit).oldCopy &&
                  HomeIn(t, kContentServersUnit).folder == t.mod && !HomeIn(t, kContentServersUnit).oldCopy &&
                  c.NewFiles() == Files{"multivoid.ini=i"},
              "with no data folder all is the mod's, and what was taken over is an old copy");
    }
    fs::remove_all(scratch, ec);
    if (passed == total) UE_LOGI("data_home selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("data_home selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::data_home
