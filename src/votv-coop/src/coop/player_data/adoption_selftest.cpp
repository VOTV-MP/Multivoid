// coop/player_data/adoption_selftest.cpp -- the boot selftest of the taking over
// (coop/player_data/adoption.h): on scratch folders of made-up files, each case with a second start after it.

#include "coop/player_data/adoption.h"

#include "coop/player_data/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <sddl.h>

#include <algorithm>
#include <fstream>
#include <iterator>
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
        return Adopt((root / L"old").native(), (root / L"new").native(), hash, "pc", seams, true);
    }
    // The mod's folder without the mark.
    Files OldFiles() const {
        Files files = Tree(Old(L""));
        std::erase_if(files, [](const std::string& f) { return f.starts_with("adopted.txt="); });
        return files;
    }
    // The data folder's files but the server folders' seals, with the time cut off a renamed-aside name.
    Files NewFiles() const {
        const std::string mark = ".replaced-";
        Files files = Tree(New(L""));
        std::erase_if(files, [](const std::string& f) { return f.find("/home=") != std::string::npos; });
        for (std::string& f : files)
            if (const size_t at = f.find(mark); at != std::string::npos)
                f.erase(at + mark.size() - 1, f.find_first_of("/=", at) - (at + mark.size() - 1));
        return files;
    }
    // The mark's lines, each as `<unit>:<state>`, sorted.
    Files States() const {
        std::ifstream in(Old(L"adopted.txt"), std::ios::binary);
        Files out;
        for (std::string line; std::getline(in, line);)
            out.push_back(line.substr(0, line.find('\t')) + ":" + line.substr(line.rfind('\t') + 1));
        std::sort(out.begin(), out.end());
        return out;
    }
    void EmptyData() const {
        std::error_code ec;
        fs::remove_all(New(L""), ec);
        fs::create_directories(New(L""), ec);
    }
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
    return t.pending.differ.empty() && t.pending.copiedServers.empty() && t.pending.gone.empty() &&
           t.pending.fromMod.empty();
}

// The mark's four lines of the whole install: the three files in `file`'s state, the server folder in `server`'s.
Files Marked(const char* file, const char* server) {
    return {std::string("content_servers.txt:") + file, std::string("multivoid-players.txt:") + file,
            std::string("multivoid.ini:") + file, std::string("multivoid_servers\\s1:") + server};
}

std::string Text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// `file` made one that cannot be replaced, and back.
void ReadOnly(const fs::path& file, bool on) {
    std::error_code ec;
    fs::permissions(file, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    on ? fs::perm_options::remove : fs::perm_options::add, ec);
}

// `folder` made one that reads and takes no new file, and back; what is in it stays writable.
bool TakesNewFiles(const fs::path& folder, bool takes) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    const wchar_t* const sddl = takes ? L"D:(A;OICI;FA;;;WD)" : L"D:P(A;;FR;;;WD)(A;OICIIO;FA;;;WD)";
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) return false;
    const bool done = ::SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, sd) != 0;
    ::LocalFree(sd);
    return done;
}

// A start that ends after `step`, as a game that dies there does. True when it got that far.
bool Dies(const Case& c, char step) {
    Seams seams;
    seams.after = [step](char done, const fs::path&) {
        if (done == step) throw std::runtime_error("selftest");
    };
    try {
        c.Start(seams);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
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
        check(c.States() == Marked("done", "copied"), "a copied file is done with, a copied server folder not yet");
        Put(c.New(L"multivoid_servers/s1/bans.json"), "b2");
        t = c.Start();
        check(t.pending.copiedServers == Units{kServer} && t.pending.differ.empty(),
              "a copied server folder used since is named as copied, never as differing");
        Put(c.New(L"multivoid_servers/s1/bans.json"), "b");
        check(Told(t, kServer) && t.pending.copiedServers.empty() && Quiet(c.Start()) &&
                  c.States() == Marked("done", "done"),
              "told, it is said no more");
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
        const Table t = Adopt(c.Old(L"").native(), c.Old(L"").native(), hash, "pc", {}, true);
        check(Quiet(t) && InData(t, kIniUnit) && Tree(c.Old(L"")) == kInstall && !SealRuleIn(t, kServer).judged,
              "one folder under both names takes nothing over, writes no mark and judges no seal");
    }
    {
        const Case c = Make(scratch, L"seal", hash);
        Put(c.Old(L"multivoid_servers/s1/bans.json"), "b");
        Put(c.Old(L"multivoid_servers/s1/home"), "bound=elsewhere\n");
        Table t = c.Start();
        const fs::path sealed = c.New(L"multivoid_servers/s1");
        check(home_seal::Read(sealed, "pc") == home_seal::Seal::Own && SealRuleIn(t, kServer).judged &&
                  !SealRuleIn(t, kServer).oldCopy && t.pending.copiedServers == Units{kServer},
              "a server folder's copy is sealed as this PC's, not as its old folder was, and is judged");
        Put(c.Old(L"multivoid_servers/s1/home"), "bound=another\n");
        t = c.Start();
        check(t.pending.copiedServers == Units{kServer} && t.pending.differ.empty() &&
                  home_seal::Read(c.Old(L"multivoid_servers/s1"), "another") == home_seal::Seal::Own,
              "a seal is no part of a server folder's digest, and the old one's is left as it is");
    }
    {
        const Case c = Make(scratch, L"emptied", hash);
        PutInstall(c);
        c.Start();
        c.EmptyData();
        Table t = c.Start();
        const bool first = t.pending.gone.size() == 4 && InData(t, kIniUnit) && c.States() == Marked("gone", "gone");
        Put(c.New(L"multivoid.ini"), "made");
        t = c.Start();
        check(first && t.pending.gone.size() == 4 && t.pending.differ.empty() &&
                  c.NewFiles() == Files{"multivoid.ini=made"} && c.OldFiles() == kInstall,
              "what is gone stays an open question, whatever is made in its place");
        check(Answer(t, true) && t.pending.gone.empty() && c.States() == Marked("take", "take") &&
                  c.NewFiles() == Files{"multivoid.ini=made"},
              "take them: every line is answered, and nothing moves until the next start");
        t = c.Start();
        Files taken = kInstall;
        taken.push_back("multivoid.ini.replaced=made");
        std::sort(taken.begin(), taken.end());
        check(Quiet(t) && InData(t, kIniUnit) && InData(t, kServer) && c.NewFiles() == taken &&
                  c.OldFiles() == kInstall && c.States() == Marked("done", "done"),
              "the next start takes them, and what stood there is kept beside them");
        check(Quiet(c.Start()) && c.NewFiles() == taken, "they are taken once");
    }
    {
        const Case c = Make(scratch, L"fresh", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        c.Start();
        c.EmptyData();
        Table t = c.Start();
        const bool answered = Answer(t, false);
        t = c.Start();
        check(answered && Quiet(t) && InData(t, kIniUnit) && c.NewFiles().empty() &&
                  c.States() == Files{"multivoid.ini:fresh"},
              "start fresh: never asked again while the place stays empty");
        Put(c.Old(L"multivoid.ini"), "i2");
        t = c.Start();
        check(Quiet(t) && c.NewFiles() == Files{"multivoid.ini=i2"}, "a changed old file starts over");
    }
    // "Take them" interrupted, a file's and a server folder's: a game that ends between its two steps, and a
    // copy that fails.
    for (const bool tree : {false, true}) {
        const wchar_t* file = tree ? L"multivoid_servers/s1/bans.json" : L"multivoid.ini";
        const wchar_t* place = tree ? L"multivoid_servers/s1" : L"multivoid.ini";
        const std::wstring unit = tree ? kServer : std::wstring(kIniUnit);
        const Files both = tree ? Files{"multivoid_servers/s1.replaced/bans.json=made", "multivoid_servers/s1/bans.json=b"}
                                : Files{"multivoid.ini.replaced=made", "multivoid.ini=b"};
        const Files made = tree ? Files{"multivoid_servers/s1/bans.json=made"} : Files{"multivoid.ini=made"};
        const Files old = tree ? Files{"multivoid_servers/s1/bans.json=b"} : Files{"multivoid.ini=b"};
        // Copied, gone, something made in its place, and "take them" answered.
        const auto answered = [&](const wchar_t* name) {
            const Case c = Make(scratch, name, hash);
            Put(c.Old(file), "b");
            c.Start();
            c.EmptyData();
            Table t = c.Start();
            Put(c.New(file), "made");
            Answer(t, true);
            return c;
        };
        {
            const Case c = answered(tree ? L"taket-kill" : L"take-kill");
            const Files aside = tree ? Files{"multivoid_servers/s1.replaced/bans.json=made"}
                                     : Files{"multivoid.ini.replaced=made"};
            const bool died = Dies(c, 'r');
            Table t = c.Start();
            check(died && t.pending.gone == Units{unit} && c.NewFiles() == aside && c.OldFiles() == old,
                  "a game ended while taking them: the next start asks again, and what stood there is kept");
            const bool again = Answer(t, true);
            t = c.Start();
            check(again && Quiet(t) && InData(t, unit) && c.NewFiles() == both, "answered again, they are taken");
        }
        {
            const Case c = answered(tree ? L"taket-unmarked" : L"take-unmarked");
            ReadOnly(c.Old(L"adopted.txt"), true);
            Table t = c.Start();
            const bool held = Quiet(t) && InData(t, unit) && c.NewFiles() == made && c.States().size() == 1 &&
                              c.States()[0].ends_with(":take");
            ReadOnly(c.Old(L"adopted.txt"), false);
            check(held, "an answer that cannot be marked done is not carried out");
            t = c.Start();
            check(Quiet(t) && c.NewFiles() == both && c.States()[0].ends_with(":done"), "and is, once it can be");
        }
        {
            const Case c = answered(tree ? L"taket-fail" : L"take-fail");
            Seams seams;
            // A folder under the copy's temporary name makes the copy fail.
            seams.after = [&c, place](char done, const fs::path&) {
                if (done == 'r')
                    Put(c.New(place).native() + L".adopting-" + std::to_wstring(::GetCurrentProcessId()) + L"/k", "k");
            };
            Table t = c.Start(seams);
            check(InData(t, unit) && c.NewFiles() == made && c.States().size() == 1 && c.States()[0].ends_with(":take"),
                  "a copy that fails puts what stood there back and keeps the answer");
            t = c.Start();
            check(Quiet(t) && InData(t, unit) && c.NewFiles() == both, "a later start carries the answer out");
        }
    }
    {
        const Case c = Make(scratch, L"word", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        c.Start();
        std::string line;
        {
            std::ifstream in(c.Old(L"adopted.txt"), std::ios::binary);
            std::getline(in, line);
        }
        line = line.substr(0, line.rfind('\t') + 1) + "later\n";
        Put(c.Old(L"adopted.txt"), line.c_str());
        c.EmptyData();
        const Table t = c.Start();
        Put(c.Old(L"content_servers.txt"), "c");
        c.Start();
        check(Quiet(t) && c.NewFiles() == Files{"content_servers.txt=c"} &&
                  c.States() == Files{"content_servers.txt:done", "multivoid.ini:later"},
              "an unknown word is kept as it is, and there is nothing to do about its unit");
    }
    {
        const Case c = Make(scratch, L"unsaved", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        c.Start();
        c.EmptyData();
        ReadOnly(c.Old(L"adopted.txt"), true);
        Table t = c.Start();
        const bool held = t.pending.gone == Units{kIniUnit} && !Answer(t, true) && t.pending.gone == Units{kIniUnit};
        ReadOnly(c.Old(L"adopted.txt"), false);
        check(held, "an answer that cannot be written leaves the question pending");
        check(Answer(t, false) && t.pending.gone.empty() && c.States() == Files{"multivoid.ini:fresh"},
              "an answer turns the line that the start could not write");
    }
    {
        const Case c = Make(scratch, L"unlined", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        c.Start();
        c.EmptyData();
        Table t = c.Start();
        Put(c.Old(L"adopted.txt"), "");
        const bool made = Answer(t, true) && c.States() == Files{"multivoid.ini:take"};
        t = c.Start();
        check(made && c.NewFiles() == Files{"multivoid.ini=i"}, "an answer makes the line when there is none");
    }
    {
        const Case c = Make(scratch, L"unread", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        Put(c.Old(L"content_servers.txt"), "c");
        c.Start();
        c.EmptyData();
        Table t = c.Start();
        Answer(t, false);
        Put(c.New(L"multivoid.ini"), "made");
        const std::string mark = Text(c.Old(L"adopted.txt"));
        const HANDLE holder = ::CreateFileW(c.Old(L"adopted.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                            0, nullptr);
        t = c.Start();
        if (holder != INVALID_HANDLE_VALUE) ::CloseHandle(holder);
        check(holder != INVALID_HANDLE_VALUE && Quiet(t) && InData(t, kIniUnit) && Text(c.Old(L"adopted.txt")) == mark &&
                  c.NewFiles() == Files{"content_servers.txt=c", "multivoid.ini=made"},
              "with a mark that cannot be read, what stands is not compared, what does not is copied, the mark is left");
    }
    {
        const Case c = Make(scratch, L"unwritten", hash);
        Put(c.Old(L"multivoid.ini"), "mine");
        Put(c.New(L"multivoid.ini"), "theirs");
        Put(c.Old(L"adopted.txt"), "");
        ReadOnly(c.Old(L"adopted.txt"), true);
        const Table t = c.Start();
        const bool held = Quiet(t) && InData(t, kIniUnit) && c.NewFiles() == Files{"multivoid.ini=theirs"} &&
                          c.States().empty();
        ReadOnly(c.Old(L"adopted.txt"), false);
        check(held, "a difference that cannot be marked is not told, and the data folder's stays");
    }
    if (coop::atomic_file::VolumeKeepsAcls(scratch)) {
        const Case c = Make(scratch, L"no-new-file", hash);
        Put(c.Old(L"multivoid.ini"), "i");
        Put(c.Old(L"content_servers.txt"), "c");
        Put(c.New(L"multivoid.ini"), "theirs");
        const bool shut = TakesNewFiles(c.New(L""), false);
        const Table t = c.Start();
        TakesNewFiles(c.New(L""), true);
        const Home answers = HomeIn(t, kContentServersUnit);
        check(shut && t.pending.readOnly && !t.pending.unusable && InData(t, kIniUnit) && answers.folder == t.mod &&
                  !answers.oldCopy && t.pending.fromMod == Units{kContentServersUnit} &&
                  c.NewFiles() == Files{"multivoid.ini=theirs"},
              "a data folder that takes no file: what is in it is used, what is not stays the mod's");
    } else {
        UE_LOGI("data_home selftest: the folder that takes no file is skipped -- the volume keeps no ACLs");
    }
    {
        const Case c = Make(scratch, L"unlisted", hash);
        Put(c.Old(L"multivoid_servers"), "not a folder");
        Table t = c.Start();
        const bool mods = HomeIn(t, kServer).folder == t.mod;
        Put(c.New(L"multivoid_servers/s1/bans.json"), "b");
        t = c.Start();
        check(mods && InData(t, kServer),
              "server folders that cannot be listed leave the data folder's in force when it has them");
    }
    // A game that ends after each step of a copy, a file's and a server folder's; the next start finishes it.
    for (const bool tree : {false, true}) {
        const wchar_t* file = tree ? L"multivoid_servers/s1/bans.json" : L"multivoid.ini";
        const Files want = tree ? Files{"multivoid_servers/s1/bans.json=b"} : Files{"multivoid.ini=b"};
        for (const char step : {'a', 'c', 'd'}) {
            const std::wstring name = std::wstring(tree ? L"killt-" : L"kill-") + static_cast<wchar_t>(step);
            const Case c = Make(scratch, name.c_str(), hash);
            Put(c.Old(file), "b");
            const bool died = Dies(c, step);
            const Table t = c.Start();
            const bool told = tree ? t.pending.copiedServers == Units{kServer} : Quiet(t);
            check(died && c.NewFiles() == want && c.OldFiles() == want && told && t.pending.differ.empty() &&
                      t.pending.fromMod.empty(),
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
        const Table t = Adopt(c.Old(L"").native(), std::wstring(), hash, "pc", {}, true);
        check(t.pending.unusable && HomeIn(t, kIniUnit).folder == t.mod && HomeIn(t, kIniUnit).oldCopy &&
                  HomeIn(t, kContentServersUnit).folder == t.mod && !HomeIn(t, kContentServersUnit).oldCopy &&
                  c.NewFiles() == Files{"multivoid.ini=i"} && !SealRuleIn(t, kServer).judged &&
                  !SealRuleIn(t, kServer).oldCopy && SealRuleIn(t, kIniUnit).oldCopy,
              "with no data folder all is the mod's, and what was taken over is an old copy");
    }
    fs::remove_all(scratch, ec);
    if (passed == total) UE_LOGI("data_home selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("data_home selftest: %d/%d checks passed", passed, total);
    return passed == total;
}

}  // namespace coop::data_home
