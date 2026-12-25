// coop/net/identity_key_file_selftest.cpp -- the boot checks of a load (identity_key_file.h ResolveAt):
// this account's key, another machine's, a blocked one, a second account beside the first, a machine
// whose id cannot be read, and a copied key file that carries a line this build does not read. On scratch
// folders of made-up keys and a made-up machine id, what a refused open is worth handed in. No real key
// is read and no real id is touched.

#include "identity_key_file.h"

#include "coop/atomic_file/scratch_tree.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>

namespace coop::net::identity_key_file {

namespace {

namespace fs = std::filesystem;

const std::string kMachine = "multivoid-selftest-machine";  // made up: never this PC's id

struct Key {
    uint8_t bytes[kPrivKeyBytes]{};
    bool operator==(const Key& other) const { return std::memcmp(bytes, other.bytes, kPrivKeyBytes) == 0; }
};

Key MadeUp(uint8_t fill) {
    Key k;
    std::memset(k.bytes, fill, kPrivKeyBytes);
    return k;
}

// One folder's two files; `folder` and `account` are what an open of either is refused with, when set.
struct Case {
    KeyFiles at;
    std::shared_ptr<std::optional<ReadResult>> folder = std::make_shared<std::optional<ReadResult>>();
    std::shared_ptr<std::optional<ReadResult>> account = std::make_shared<std::optional<ReadResult>>();
    Resolved last;
    Key Load(const std::string& machine = kMachine) {
        Key k;
        last = ResolveAt(at, machine, k.bytes);
        return k;
    }
};

Case Make(const fs::path& scratch, const wchar_t* name) {
    std::error_code ec;
    fs::create_directories(scratch / name, ec);
    Case c;
    c.at.key = (scratch / name / L"multivoid_identity.key").wstring();
    c.at.account = (scratch / name / L"multivoid_identity_0123456789abcdef.key").wstring();
    c.at.refused = [folder = c.folder, account = c.account,
                    key = c.at.key, own = c.at.account](const std::wstring& path) -> std::optional<ReadResult> {
        if (path == key) return *folder;
        if (path == own) return *account;
        return std::nullopt;
    };
    c.at.quiet = true;
    return c;
}

bool Seed(const std::wstring& path, const Key& key, const std::string& machine = kMachine) {
    unsigned long err = 0;
    return WriteKeyFile(path, key.bytes, machine, &err, coop::atomic_file::Mode::CreateOnly);
}

bool There(const std::wstring& path) {
    std::error_code ec;
    return fs::exists(path, ec);
}

// `path` holds `key`, sealed to the made-up machine.
bool Holds(const std::wstring& path, const Key& key) {
    Key got;
    const KeyRead read = ReadKeyFile(path, kMachine, got.bytes);
    return read.result == ReadResult::Loaded && got == key && read.sealed;
}

std::string Bytes(const std::wstring& path) {
    std::ifstream in(fs::path(path), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// The one file beside `key` set aside as another machine's, "" when there is none or more.
std::wstring Aside(const std::wstring& key) {
    std::error_code ec;
    std::wstring found;
    int count = 0;
    const std::wstring prefix = fs::path(key).filename().wstring() + L".foreign-";
    for (fs::directory_iterator it(fs::path(key).parent_path(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(prefix, 0) == 0) {
            found = it->path().wstring();
            ++count;
        }
    return count == 1 ? found : std::wstring{};
}

bool RunLoadSelftestBody() {
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("identity load selftest: skipped -- no data folder");
        return true;
    }
    const fs::path scratch = coop::atomic_file::scratch::Make(dataDir, L"multivoid.selftest-key.");
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("identity load selftest FAIL: %s", what);
    };
    const Key theirs = MadeUp(0x11), own = MadeUp(0x22);
    {
        Case c = Make(scratch, L"first");
        const Key first = c.Load();
        const bool minted = c.last.outcome == Outcome::Minted && Holds(c.at.key, first);
        const Key second = c.Load();
        check(minted && c.last.outcome == Outcome::Loaded && first == second && !There(c.at.account),
              "a first start does not make one key that the next start loads");
    }
    {
        Case c = Make(scratch, L"foreign");
        const bool seeded = Seed(c.at.key, theirs, "multivoid-selftest-elsewhere");
        const std::string was = Bytes(c.at.key);
        const Key first = c.Load();
        const std::wstring aside = Aside(c.at.key);
        check(seeded && c.last.outcome == Outcome::Minted && !(first == theirs) && Holds(c.at.key, first) &&
                  !aside.empty() && Bytes(aside) == was,
              "another machine's key is not set aside as it was, with a new one made");
    }
    {
        Case c = Make(scratch, L"blocked");
        const bool seeded = Seed(c.at.key, theirs);
        const std::string was = Bytes(c.at.key);
        bool kept = seeded;
        for (const ReadResult answer : {ReadResult::Denied, ReadResult::OwnerUnread, ReadResult::Unreadable}) {
            *c.folder = answer;
            c.Load();
            kept = kept && c.last.outcome == Outcome::Temporary &&
                   c.last.where == peer_identity::KeyPlace::ModFolder && !There(c.at.account) &&
                   Bytes(c.at.key) == was;
        }
        check(kept, "a blocked key is not waited for, or something was written");
        c.folder->reset();
        check(c.Load() == theirs && c.last.outcome == Outcome::Loaded, "a freed key does not load again");
    }
    {
        Case c = Make(scratch, L"second");
        const bool seeded = Seed(c.at.key, theirs);
        const std::string was = Bytes(c.at.key);
        *c.folder = ReadResult::Others;
        const Key first = c.Load();
        const bool minted = c.last.outcome == Outcome::Minted && Holds(c.at.account, first);
        const Key second = c.Load();
        check(seeded && minted && c.last.outcome == Outcome::Loaded && first == second && !(first == theirs) &&
                  Bytes(c.at.key) == was,
              "a second account does not keep one key of its own, or touched the folder's");
        *c.account = ReadResult::Unreadable;
        c.Load();
        check(c.last.outcome == Outcome::Temporary && c.last.where == peer_identity::KeyPlace::AccountFile &&
                  Bytes(c.at.key) == was,
              "a new key is made while this account's own cannot be read, or its file is not named");
    }
    {
        // The folder's key deleted: an account keeps the key it already has.
        Case c = Make(scratch, L"deleted");
        const bool seeded = Seed(c.at.account, own);
        check(seeded && c.Load() == own && c.last.outcome == Outcome::Loaded && !There(c.at.key),
              "this account's own key is not used when the folder's is gone");
    }
    {
        Case c = Make(scratch, L"unsealable");
        const Key first = c.Load(std::string());  // no machine id
        Key got;
        const KeyRead plain = ReadKeyFile(c.at.key, kMachine, got.bytes);
        const bool written = c.last.outcome == Outcome::Minted && plain.result == ReadResult::Loaded &&
                             !plain.sealed && plain.bound == "none" && got == first;
        const Key second = c.Load();
        check(written && first == second && c.last.outcome == Outcome::Loaded && Holds(c.at.key, first),
              "a key made with no machine id is not plain, or is not sealed once the id reads");
    }
    {
        // A key file copied here by hand, with a line this build does not read.
        Case c = Make(scratch, L"copied");
        const std::wstring source = (scratch / L"copied" / L"source.key").wstring();
        const bool seeded = Seed(source, theirs);
        std::string text = Bytes(source);
        const size_t bound = text.find("\nbound=");
        if (bound != std::string::npos) text.insert(bound, "\nprovisional=1");
        const bool copied =
            seeded && bound != std::string::npos &&
            coop::atomic_file::Write(c.at.key, text, coop::atomic_file::Mode::CreateOnly,
                                     coop::atomic_file::Sync::Cached).ok();
        check(copied && c.Load() == theirs && c.last.outcome == Outcome::Loaded && Aside(c.at.key).empty(),
              "a copied key file of this machine does not load");
    }
    {
        Case c = Make(scratch, L"no-folder");
        c.at.key.clear();
        c.at.account.clear();
        c.Load();
        check(c.last.keyed && c.last.outcome == Outcome::Temporary &&
                  c.last.where == peer_identity::KeyPlace::ModFolder && fs::is_empty(scratch / L"no-folder"),
              "with no mod folder the key is not temporary, or something was written");
    }
    std::error_code ec;
    fs::remove_all(scratch, ec);
    if (pass == total) UE_LOGI("identity load selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("identity load selftest: %d/%d checks passed", pass, total);
    return pass == total;
}

}  // namespace

bool RunLoadSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunLoadSelftestBody(); });
    return verdict;
}

}  // namespace coop::net::identity_key_file
