// coop/net/identity_key_file_selftest.cpp -- the boot checks of a load over its two places
// (identity_key_file.h ResolveAt) where the mod folder's key cannot be opened and Windows does not say
// whose it is: on scratch folders of made-up keys and a made-up machine id, what a refused open is worth
// handed in. No real key is read and no real id is touched.

#include "identity_key_file.h"

#include "coop/player_data/scratch_tree.h"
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

// One pair of places; `folder` is what an open of the old folder's key is refused with, when set.
struct Case {
    Places at;
    std::shared_ptr<std::optional<ReadResult>> folder = std::make_shared<std::optional<ReadResult>>();
    Resolved last;
    Key Load() {
        Key k;
        last = ResolveAt(at, kMachine, k.bytes);
        return k;
    }
};

Case Make(const fs::path& scratch, const wchar_t* name) {
    std::error_code ec;
    fs::create_directories(scratch / name / L"old", ec);
    fs::create_directories(scratch / name / L"new", ec);
    Case c;
    c.at.newFile = (scratch / name / L"new" / L"multivoid_identity.key").wstring();
    c.at.oldFile = (scratch / name / L"old" / L"multivoid_identity.key").wstring();
    c.at.account = (scratch / name / L"old" / L"multivoid_identity_0123456789abcdef.key").wstring();
    c.at.refused = [folder = c.folder, old = c.at.oldFile](const std::wstring& path) {
        return path == old ? *folder : std::nullopt;
    };
    c.at.quiet = true;
    return c;
}

bool Seed(const std::wstring& path, const Key& key) {
    unsigned long err = 0;
    return WriteKeyFile(path, key.bytes, kMachine, &err, coop::atomic_file::Mode::CreateOnly);
}

bool There(const std::wstring& path) {
    std::error_code ec;
    return fs::exists(path, ec);
}

// `path` holds `key`, and carries the provisional line exactly when `provisional`.
bool Holds(const std::wstring& path, const Key& key, bool provisional) {
    Key got;
    const KeyRead read = ReadKeyFile(path, kMachine, got.bytes);
    return read.result == ReadResult::Loaded && got == key && read.sealed && read.provisional == provisional;
}

std::string Bytes(const std::wstring& path) {
    std::ifstream in(fs::path(path), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A made-up owner that is neither this account nor Administrators: a well-known service account.
std::vector<uint8_t> OtherAccount() {
    std::vector<uint8_t> sid(SECURITY_MAX_SID_SIZE);
    DWORD size = static_cast<DWORD>(sid.size());
    if (!::CreateWellKnownSid(WinNetworkServiceSid, nullptr, sid.data(), &size)) return {};
    sid.resize(size);
    return sid;
}

// The one file beside `newFile` set aside as a provisional key, "" when there is none or more.
std::wstring Aside(const std::wstring& newFile) {
    std::error_code ec;
    std::wstring found;
    int count = 0;
    const std::wstring prefix = fs::path(newFile).filename().wstring() + L".provisional-";
    for (fs::directory_iterator it(fs::path(newFile).parent_path(), ec), end; !ec && it != end; it.increment(ec))
        if (it->path().filename().wstring().rfind(prefix, 0) == 0) {
            found = it->path().wstring();
            ++count;
        }
    return count == 1 ? found : std::wstring{};
}

bool RunPlacesSelftestBody() {
    const std::wstring dataDir = ue_wrap::paths::ModDataDir();
    if (dataDir.empty()) {
        UE_LOGI("identity places selftest: skipped -- no data folder");
        return true;
    }
    const fs::path scratch = coop::player_data::scratch::Make(dataDir, L"multivoid.selftest-places.");
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("identity places selftest FAIL: %s", what);
    };
    const Key theirs = MadeUp(0x11), own = MadeUp(0x22);
    {
        Case c = Make(scratch, L"second");
        const bool seeded = Seed(c.at.oldFile, theirs);
        *c.folder = ReadResult::OwnerUnread;
        const Key first = c.Load();
        const bool minted = c.last.outcome == Outcome::Minted && c.last.provisional;
        const Key second = c.Load();
        check(seeded && minted && c.last.outcome == Outcome::Loaded && first == second && !(first == theirs) &&
                  Holds(c.at.newFile, first, true) && Holds(c.at.oldFile, theirs, false) && !There(c.at.account),
              "a second account does not keep one key over two starts, or touched the old one");
        // Blocked once: the old key opens at the next start.
        c.folder->reset();
        const Key back = c.Load();
        const std::wstring aside = Aside(c.at.newFile);
        check(back == theirs && c.last.outcome == Outcome::Loaded && !c.last.provisional &&
                  Holds(c.at.newFile, theirs, false) && !aside.empty() && Holds(aside, first, true) &&
                  !There(c.at.oldFile),
              "an old key that opens again is not taken back, or the provisional one is lost");
    }
    {
        Case c = Make(scratch, L"gone");
        const bool seeded = Seed(c.at.oldFile, theirs);
        *c.folder = ReadResult::OwnerUnread;
        const Key first = c.Load();
        std::error_code ec;
        fs::remove(c.at.oldFile, ec);
        c.folder->reset();
        const Key next = c.Load();
        check(seeded && first == next && !c.last.provisional && Holds(c.at.newFile, first, false),
              "with the old folder's key gone the line is not dropped");
    }
    {
        Case c = Make(scratch, L"account");
        const bool seeded = Seed(c.at.oldFile, theirs) && Seed(c.at.account, own);
        *c.folder = ReadResult::OwnerUnread;
        const Key first = c.Load();
        const Key second = c.Load();
        check(seeded && first == own && second == own && c.last.provisional && Holds(c.at.newFile, own, true) &&
                  Holds(c.at.account, own, false) && Holds(c.at.oldFile, theirs, false),
              "this account's own key is not used, or does not stand where it was");
        *c.folder = ReadResult::Others;
        const Key last = c.Load();
        check(last == own && !c.last.provisional && Holds(c.at.newFile, own, false) && !There(c.at.account) &&
                  Holds(c.at.oldFile, theirs, false),
              "another account's folder key does not make this account's key final");
    }
    {
        // The folder key opens later, and this account's own file there says it was never ours.
        Case c = Make(scratch, L"had-own");
        const bool seeded = Seed(c.at.oldFile, theirs) && Seed(c.at.account, own);
        const std::string was = Bytes(c.at.oldFile);
        *c.folder = ReadResult::OwnerUnread;
        c.Load();
        c.folder->reset();
        bool kept = seeded;
        for (int start = 0; start < 2; ++start)
            kept = kept && c.Load() == own && !c.last.provisional && Holds(c.at.newFile, own, false) &&
                   Aside(c.at.newFile).empty() && Bytes(c.at.oldFile) == was;
        check(kept, "a folder key that opens replaces the account's own, or was touched");
    }
    {
        // The same by the owner alone, the provisional key a new one.
        Case c = Make(scratch, L"owner");
        const bool seeded = Seed(c.at.oldFile, theirs);
        const std::string was = Bytes(c.at.oldFile);
        *c.folder = ReadResult::OwnerUnread;
        const Key minted = c.Load();
        c.folder->reset();
        c.at.folderKeyOwner = [other = OtherAccount()] { return other; };
        bool kept = seeded && !(minted == theirs);
        for (int start = 0; start < 2; ++start)
            kept = kept && c.Load() == minted && !c.last.provisional && Holds(c.at.newFile, minted, false) &&
                   Aside(c.at.newFile).empty() && Bytes(c.at.oldFile) == was;
        check(kept, "another account's folder key replaces the one in use, or was touched");
    }
    {
        Case c = Make(scratch, L"locked");
        const bool seeded = Seed(c.at.oldFile, theirs);
        *c.folder = ReadResult::OwnerUnread;
        const Key first = c.Load();
        bool kept = seeded;
        for (const ReadResult answer : {ReadResult::Unreadable, ReadResult::Denied}) {
            *c.folder = answer;
            kept = kept && c.Load() == first && c.last.outcome == Outcome::Loaded && c.last.provisional &&
                   Holds(c.at.newFile, first, true) && Holds(c.at.oldFile, theirs, false);
        }
        check(kept, "a locked old key changes a provisional start");
    }
    {
        Case c = Make(scratch, L"ours");
        const bool seeded = Seed(c.at.oldFile, theirs);
        *c.folder = ReadResult::Denied;
        c.Load();
        check(seeded && c.last.outcome == Outcome::Temporary && c.last.where == peer_identity::KeyPlace::ModFolder &&
                  !There(c.at.newFile),
              "a blocked key of our own is not temporary under the mod's folder, or something was written");
        *c.folder = ReadResult::Others;
        c.Load();
        check(c.last.outcome == Outcome::Minted && !c.last.provisional && There(c.at.newFile) &&
                  Holds(c.at.oldFile, theirs, false),
              "another account's folder key does not give a final new key");
    }
    {
        Case c = Make(scratch, L"held-own");
        const bool seeded = Seed(c.at.oldFile, theirs) && Seed(c.at.account, own);
        c.at.refused = [old = c.at.oldFile, mine = c.at.account](const std::wstring& path) -> std::optional<ReadResult> {
            if (path == old) return ReadResult::OwnerUnread;
            if (path == mine) return ReadResult::Unreadable;
            return std::nullopt;
        };
        c.Load();
        check(seeded && c.last.outcome == Outcome::Temporary &&
                  c.last.where == peer_identity::KeyPlace::AccountFile && !There(c.at.newFile),
              "a new key is made while this account's own cannot be read, or its file is not named");
    }
    {
        Case c = Make(scratch, L"saves");
        const bool seeded = Seed(c.at.newFile, own);
        c.at.refused = [mine = c.at.newFile](const std::wstring& path) -> std::optional<ReadResult> {
            if (path == mine) return ReadResult::Unreadable;
            return std::nullopt;
        };
        c.Load();
        check(seeded && c.last.outcome == Outcome::Temporary && c.last.where == peer_identity::KeyPlace::SavesFolder,
              "a locked key beside the saves is not named as that one");
    }
    {
        Case c = Make(scratch, L"second-player");
        const bool seeded = Seed(c.at.oldFile, theirs) && Seed(c.at.account, own);
        const std::wstring folderKey = c.at.oldFile, accountKey = c.at.account;
        c.at.ownOnly = true;
        c.at.oldFile.clear();  // as Resolve leaves them for a second player
        c.at.account.clear();
        Key unsealed;
        const Resolved bare = ResolveAt(c.at, std::string(), unsealed.bytes);  // no machine id
        check(bare.keyed && bare.outcome == Outcome::Temporary && bare.where == peer_identity::KeyPlace::SavesFolder &&
                  !There(c.at.newFile),
              "a second player with no seal is not temporary under its own folder, or something was written");
        const Key first = c.Load();
        const bool minted = c.last.outcome == Outcome::Minted && !c.last.provisional;
        const Key second = c.Load();
        check(seeded && minted && c.last.outcome == Outcome::Loaded && first == second && !(first == theirs) &&
                  !(first == own) && Holds(folderKey, theirs, false) && Holds(accountKey, own, false),
              "a second player of this PC takes or removes a key of the mod's folder");
    }
    std::error_code ec;
    fs::remove_all(scratch, ec);
    if (pass == total) UE_LOGI("identity places selftest: ALL PASS (%d checks)", total);
    else UE_LOGE("identity places selftest: %d/%d checks passed", pass, total);
    return pass == total;
}

}  // namespace

bool RunPlacesSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunPlacesSelftestBody(); });
    return verdict;
}

}  // namespace coop::net::identity_key_file
