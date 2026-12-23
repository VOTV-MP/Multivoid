// coop/net/identity_key_file.cpp -- see coop/net/identity_key_file.h for WHY.

#include "identity_key_file.h"

#include "identity_crypto.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/mod_data/legacy_note.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <cwchar>
#include <filesystem>
#include <optional>
#include <system_error>
#include <vector>

namespace coop::net::identity_key_file {

namespace {

using identity_crypto::ApplyKeyFileAcl;
using identity_crypto::FromHex;
using identity_crypto::KeyFileAcl;
using identity_crypto::PrivateAcl;
using identity_crypto::Sha256;
using identity_crypto::ToHex;
using peer_identity::KeyPlace;

const char* kKeyFileName = "multivoid_identity.key";

// How long a load waits for another game's load over the same player data folder.
constexpr DWORD kLockWaitMs = 10000;

// The named mutex of one load, held for its scope. A holder that died counts as got.
class LoadLock {
public:
    explicit LoadLock(const std::wstring& name) {
        if (!name.empty()) mutex_ = ::CreateMutexW(nullptr, FALSE, name.c_str());
        if (!mutex_) return;
        const DWORD got = ::WaitForSingleObject(mutex_, kLockWaitMs);
        held_ = got == WAIT_OBJECT_0 || got == WAIT_ABANDONED;
    }
    ~LoadLock() {
        if (held_) ::ReleaseMutex(mutex_);
        if (mutex_) ::CloseHandle(mutex_);
    }
    LoadLock(const LoadLock&) = delete;
    LoadLock& operator=(const LoadLock&) = delete;
    bool held() const { return held_; }

private:
    HANDLE mutex_ = nullptr;
    bool held_ = false;
};

// A buffer that held key or machine-id bytes, at the end of its use.
void Wipe(std::string& s) {
    if (!s.empty()) ::SecureZeroMemory(&s[0], s.size());
}

std::wstring KeyFileName() {
    std::wstring n;
    for (const char* c = kKeyFileName; *c; ++c) n.push_back(static_cast<wchar_t>(*c));
    return n;
}

std::wstring FolderOf(const std::wstring& path) {
    const size_t sep = path.find_last_of(L"\\/");
    return sep == std::wstring::npos ? path : path.substr(0, sep);
}

std::wstring LeafOf(const std::wstring& path) {
    const size_t sep = path.find_last_of(L"\\/");
    return sep == std::wstring::npos ? path : path.substr(sep + 1);
}

// HKLM\SOFTWARE\Microsoft\Cryptography\MachineGuid through the 64-bit registry view, as ASCII. Empty
// when it cannot be read (or is not ASCII, which a GUID never is), and under [dev] keepid_noid.
std::string ReadMachineGuid() {
    if (coop::config::ResolveFlag(::coop::config_registry::rows::keepid_noid)) return {};
    HKEY k = nullptr;
    if (::RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", 0,
                        KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS)
        return {};
    wchar_t buf[128] = {};
    DWORD size = sizeof(buf) - sizeof(wchar_t);  // the last wchar stays 0
    DWORD type = 0;
    const LONG rc = ::RegQueryValueExW(k, L"MachineGuid", nullptr, &type,
                                       reinterpret_cast<LPBYTE>(buf), &size);
    ::RegCloseKey(k);
    std::string out;
    if (rc == ERROR_SUCCESS && type == REG_SZ) {
        out.reserve(size / sizeof(wchar_t));
        for (size_t i = 0; i < size / sizeof(wchar_t) && buf[i] != L'\0'; ++i) {
            if (buf[i] > 0x7F) {
                Wipe(out);
                out.clear();
                break;
            }
            out.push_back(static_cast<char>(buf[i]));
        }
    }
    ::SecureZeroMemory(buf, sizeof(buf));
    return out;
}

// Renames `path` to `<path><mark><UTC yyyymmddThhmmssmmmZ>`, `-<n>` appended while that name is taken.
// Returns the new file's name (no folder), or empty with `errorOut` set when the rename failed: the key
// stays where it was, so a failed set-aside never leaves two keys.
std::wstring SetAside(const std::wstring& path, const wchar_t* mark, unsigned long* errorOut) {
    SYSTEMTIME t{};
    ::GetSystemTime(&t);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"%04u%02u%02uT%02u%02u%02u%03uZ", static_cast<unsigned>(t.wYear),
                  static_cast<unsigned>(t.wMonth), static_cast<unsigned>(t.wDay),
                  static_cast<unsigned>(t.wHour), static_cast<unsigned>(t.wMinute),
                  static_cast<unsigned>(t.wSecond), static_cast<unsigned>(t.wMilliseconds));
    const std::wstring base = path + mark + stamp;
    *errorOut = ERROR_ALREADY_EXISTS;
    for (unsigned n = 0; n < 1000; ++n) {
        const std::wstring to = n == 0 ? base : base + L"-" + std::to_wstring(n);
        if (::MoveFileExW(path.c_str(), to.c_str(), 0)) return LeafOf(to);
        const DWORD e = ::GetLastError();
        if (e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS) {
            *errorOut = e;
            return {};
        }
    }
    return {};
}

// A key left beside the executable by a build from before the key moved into the mod's folder is read
// by nothing now; say so once, so a player who looks for it finds the answer.
void NoteLegacy() {
    const std::vector<uint8_t>& sid = KeyFileAcl().userSid;
    const std::wstring names[2] = {KeyFileName(), AccountKeyFileName(sid.data(), sid.size())};
    for (const std::wstring& name : names) {
        if (name.empty()) continue;
        coop::legacy_note::Once(coop::legacy_note::LegacyFile::IdentityKey, name.c_str());
    }
}

// The file's text: its own header and the key in the form the machine id allows. Empty when a seal
// was asked for and could not be made, or does not open to the same key.
std::string TextFor(const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid, bool provisional) {
    const std::string bound = identity_crypto::BindingValue(machineGuid);
    std::string text;
    text.reserve(1024);  // no reallocation leaves a copy of the key behind
    text =
        "# Multivoid durable player identity -- KEEP THIS FILE SECRET.\n"
        "# It is what proves your identity to every host you join, and what your\n"
        "# stored inventory is named by. Never paste it into a bug report, a\n"
        "# screenshot or a Discord message.\n";
    if (bound == "none") {
        text +=
            "# The key= line is the key itself: anyone who has it can play as you. This\n"
            "# PC's id could not be read, so it is not sealed to it yet.\n"
            "key=";
        std::string hex = ToHex(priv, kPrivKeyBytes);
        text += hex;
        Wipe(hex);
    } else {
        uint8_t blob[identity_seal::kSealedBytes];
        uint8_t opened[kPrivKeyBytes]{};
        const bool sealed = identity_seal::Seal(priv, machineGuid, blob) &&
                            identity_seal::Open(blob, machineGuid, opened) == identity_seal::Answer::Opened &&
                            std::memcmp(opened, priv, kPrivKeyBytes) == 0;
        ::SecureZeroMemory(opened, sizeof(opened));
        if (!sealed) return {};
        text +=
            "# The sealed= line opens only on the Windows install that made it: a copy\n"
            "# on another PC is set aside there and that PC starts a new identity.\n"
            "sealed=";
        text += ToHex(blob, sizeof(blob));
        if (provisional) text += "\nprovisional=1";
    }
    text += "\nbound=" + bound + "\n";
    return text;
}

// A file of one load: a selftest's answer may stand for a refused open of it.
KeyRead Read(const Places& p, const std::wstring& path, const std::string& machine, uint8_t priv[kPrivKeyBytes],
             bool boundPlainOnly = false) {
    if (p.refused)
        if (const std::optional<ReadResult> answer = p.refused(path))
            return KeyRead{*answer, false, {}, ERROR_ACCESS_DENIED};
    return ReadKeyFile(path, machine, priv, boundPlainOnly);
}

// The old place's answer, and the file that gave it.
struct OldKey {
    KeyRead read;
    std::wstring path;
};

// The mod folder's file; the account's own only when that one is missing or another account's.
OldKey ReadOld(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes]) {
    OldKey k{Read(p, p.oldFile, machine, priv), p.oldFile};
    const bool others = k.read.result == ReadResult::Others;
    if (!others && k.read.result != ReadResult::Missing) return k;
    if (p.account.empty()) {
        if (others && !p.quiet)
            UE_LOGW("peer_identity: the mod folder's key file (%ls) belongs to another account and this "
                    "account's own key file cannot be named", p.oldFile.c_str());
        return k;
    }
    if (others && !p.quiet)
        UE_LOGI("peer_identity: the mod folder's key file (%ls) belongs to another account on this PC -- "
                "looking for this account's own key beside it", p.oldFile.c_str());
    const KeyRead own = Read(p, p.account, machine, priv);
    if (own.result != ReadResult::Missing) return OldKey{own, p.account};
    // No key of this account at the old place: another account's file is none of ours.
    k.read.result = ReadResult::Missing;
    return k;
}

const char* Why(ReadResult r) {
    switch (r) {
    case ReadResult::Denied:     return "this account may not open it";
    case ReadResult::OwnerUnread: return "it may not be opened, and Windows does not say whose it is";
    case ReadResult::Others:     return "it is another account's";
    case ReadResult::Unreadable: return "it could not be read";
    case ReadResult::Unjudged:   return "it cannot be judged without this machine's id or a crypto call";
    case ReadResult::Foreign:    return "a key that is not bound to this machine";
    case ReadResult::Damaged:    return "no readable key";
    case ReadResult::Loaded:
    case ReadResult::Missing:    break;
    }
    return "";
}

// What `path` is to the player, for the notice of a key file that failed.
KeyPlace PlaceOf(const Places& p, const std::wstring& path) {
    if (path == p.account) return KeyPlace::AccountFile;
    return p.same || path != p.newFile ? KeyPlace::ModFolder : KeyPlace::SavesFolder;
}

// A key for this session only: nothing is written. `where` names what failed.
void SessionOnly(uint8_t priv[kPrivKeyBytes], Resolved& r, KeyPlace where) {
    r.outcome = Outcome::Temporary;
    r.where = where;
    r.keyed = peer_identity::RandomBytes(priv, kPrivKeyBytes);
}

void Locked(const Places& p, const std::wstring& path, const KeyRead& read, uint8_t priv[kPrivKeyBytes],
            Resolved& r) {
    if (!p.quiet)
        UE_LOGW("peer_identity: the key file %ls: %s (error %lu) -- a TEMPORARY identity for this session, "
                "the file left untouched: your stored inventory will be found again once it reads",
                path.c_str(), Why(read.result), read.error);
    SessionOnly(priv, r, PlaceOf(p, path));
}

// A new key, sealed at the new place; plain at the old one when the seal cannot be made, which lasts
// until the old folder is emptied, and the next load that can seal moves it. False: a create-only write
// found a file there.
bool Mint(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes], Resolved& r) {
    r.keyed = peer_identity::RandomBytes(priv, kPrivKeyBytes);
    if (!r.keyed) return true;
    r.outcome = Outcome::Minted;
    unsigned long err = ERROR_ENCRYPTION_FAILED;
    if (identity_crypto::BindingValue(machine) != "none") {
        r.at = p.newFile;
        if (WriteKeyFile(r.at, priv, machine, &err, coop::atomic_file::Mode::CreateOnly)) return true;
    }
    if (err == ERROR_ENCRYPTION_FAILED) {
        r.at = p.oldFile;
        if (WriteKeyFile(r.at, priv, std::string(), &err, coop::atomic_file::Mode::CreateOnly)) return true;
    }
    // MTA refuses to start when its server-id.keys cannot be read or created
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:758-762); a client of a
    // single-player game still plays, on a key that does not outlast the session.
    r.outcome = Outcome::Unsaved;
    r.where = PlaceOf(p, r.at);
    r.error = err;
    return err != ERROR_ALREADY_EXISTS && err != ERROR_FILE_EXISTS;
}

// The old place's key to the new one: written, read back and compared, and the new place then holds it
// (ClearOldCopies removes the old file). Anything short of that leaves the old file and uses its key.
// False: another writer's file is already at the new place.
bool Move(const Places& p, const OldKey& old, const std::string& machine, const uint8_t priv[kPrivKeyBytes],
          Resolved& r) {
    unsigned long err = ERROR_ENCRYPTION_FAILED;
    r.outcome = Outcome::Loaded;
    if (identity_crypto::BindingValue(machine) != "none" &&
        WriteKeyFile(p.newFile, priv, machine, &err, coop::atomic_file::Mode::CreateOnly)) {
        uint8_t back[kPrivKeyBytes]{};
        const bool same = Read(p, p.newFile, machine, back, true).result == ReadResult::Loaded &&
                          std::memcmp(back, priv, kPrivKeyBytes) == 0;
        ::SecureZeroMemory(back, sizeof(back));
        if (same) {
            r.at = p.newFile;
            if (!p.quiet)
                UE_LOGI("identity: moved the key from %ls to %ls", FolderOf(old.path).c_str(),
                        FolderOf(p.newFile).c_str());
            return true;
        }
    } else if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) {
        return false;
    }
    if (!p.quiet)
        UE_LOGW("identity: the key in %ls could not be moved to %ls (error %lu) -- it is used where it is, "
                "nothing deleted", old.path.c_str(), p.newFile.c_str(), err);
    r.at = old.path;
    return true;
}

// The new place holds the key: every old file holding the same one is removed, and the temporaries a
// dead game left at both places. A different, locked or unreadable old file stays, said once.
void ClearOldCopies(const Places& p, const std::string& machine, const uint8_t priv[kPrivKeyBytes]) {
    namespace fs = std::filesystem;
    bool left = false;
    for (const std::wstring* path : {&p.oldFile, &p.account}) {
        if (path->empty()) continue;
        uint8_t other[kPrivKeyBytes]{};
        const KeyRead read = Read(p, *path, machine, other);
        const bool same = read.result == ReadResult::Loaded && std::memcmp(other, priv, kPrivKeyBytes) == 0;
        ::SecureZeroMemory(other, sizeof(other));
        if (read.result == ReadResult::Missing) continue;
        // The file the key came from is never removed, however its path is spelled.
        std::error_code ec;
        if (!same || fs::equivalent(*path, p.newFile, ec) || ec) {
            left = true;
            continue;
        }
        const bool removed = ::DeleteFileW(path->c_str()) != 0;
        const unsigned long error = removed ? 0 : ::GetLastError();
        if (p.quiet) continue;
        if (removed)
            UE_LOGI("identity: removed the old copy of the key from %ls, it is in %ls",
                    FolderOf(*path).c_str(), FolderOf(p.newFile).c_str());
        else
            UE_LOGW("identity: the key is in %ls, but its old copy in %ls could not be removed (error %lu)",
                    FolderOf(p.newFile).c_str(), FolderOf(*path).c_str(), error);
    }
    if (left && !p.quiet)
        UE_LOGW("identity: %ls holds a key file that is not the key in use or cannot be read -- left as it is",
                FolderOf(p.oldFile).c_str());
    coop::atomic_file::RemoveLeftovers(FolderOf(p.newFile), KeyFileName());
    if (!p.oldFile.empty()) coop::atomic_file::RemoveLeftovers(FolderOf(p.oldFile), KeyFileName());
    if (!p.account.empty()) coop::atomic_file::RemoveLeftovers(FolderOf(p.account), LeafOf(p.account));
}

// The mod folder's key is refused and its owner unread: a provisional key (identity_key_file.h), this
// account's own key there if it opens, else a new one. Nothing at the old place is touched. False: another
// writer's file is already at the new place.
bool Provisional(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes], Resolved& r) {
    KeyRead own;
    if (!p.account.empty()) own = Read(p, p.account, machine, priv);
    const bool loaded = own.result == ReadResult::Loaded;
    if (!loaded && own.result != ReadResult::Missing && own.result != ReadResult::Foreign &&
        own.result != ReadResult::Damaged) {
        Locked(p, p.account, own, priv, r);  // this account's own key is there and cannot be read
        return true;
    }
    if (!loaded) {
        r.keyed = peer_identity::RandomBytes(priv, kPrivKeyBytes);
        if (!r.keyed) return true;
    }
    r.outcome = loaded ? Outcome::Loaded : Outcome::Minted;
    r.at = p.newFile;
    r.provisional = true;
    unsigned long err = ERROR_ENCRYPTION_FAILED;
    if (identity_crypto::BindingValue(machine) != "none" &&
        WriteKeyFile(p.newFile, priv, machine, &err, coop::atomic_file::Mode::CreateOnly, true)) {
        if (!p.quiet)
            UE_LOGW("identity: the key in %ls cannot be opened and Windows does not say whose it is -- %s is "
                    "used for now, and the old file is looked at again at every start",
                    FolderOf(p.oldFile).c_str(), loaded ? "this account's own key there" : "a new key");
        return true;
    }
    if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) return false;
    if (!p.quiet)
        UE_LOGW("identity: a provisional key could not be written to %ls (error %lu)", p.newFile.c_str(), err);
    if (loaded) {
        r.at = p.account;
    } else if (err == ERROR_ENCRYPTION_FAILED) {
        SessionOnly(priv, r, KeyPlace::ModFolder);  // no seal, and a plain file may not carry the line
    } else {
        r.outcome = Outcome::Unsaved;
        r.error = err;
    }
    return true;
}

// The folder key opens and is not the one in use: whether it is known to be another account's. This
// account's own file at the old place holding the key in use means it had a key of its own; else the
// folder key's owner is asked.
bool AnotherAccounts(const Places& p, const std::string& machine, const uint8_t priv[kPrivKeyBytes]) {
    if (!p.account.empty()) {
        uint8_t own[kPrivKeyBytes]{};
        const bool mine = Read(p, p.account, machine, own).result == ReadResult::Loaded &&
                          std::memcmp(own, priv, kPrivKeyBytes) == 0;
        ::SecureZeroMemory(own, sizeof(own));
        if (mine) return true;
    }
    const std::vector<uint8_t> owner =
        p.folderKeyOwner ? p.folderKeyOwner() : identity_crypto::ReadOwnerSid(p.oldFile);
    return DeniedResult(owner, KeyFileAcl().userSid) == ReadResult::Others;
}

// The new place holds a provisional key, in `priv`: the mod folder's key file is looked at again. False:
// another writer's file is already at the new place.
bool LookAgain(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes], Resolved& r) {
    r.provisional = true;
    if (p.oldFile.empty()) return true;  // a folder that cannot be named has not lost its key
    uint8_t theirs[kPrivKeyBytes]{};
    const KeyRead old = Read(p, p.oldFile, machine, theirs);
    const bool loaded = old.result == ReadResult::Loaded;
    bool done = true;
    const bool same = loaded && std::memcmp(theirs, priv, kPrivKeyBytes) == 0;
    const bool others = loaded && !same && AnotherAccounts(p, machine, priv);
    if (old.result == ReadResult::Missing || old.result == ReadResult::Others || same || others) {
        unsigned long err = 0;
        r.provisional = !WriteKeyFile(p.newFile, priv, machine, &err, coop::atomic_file::Mode::Replace);
        if (r.provisional && !p.quiet)
            UE_LOGW("identity: the key in %ls could not be made final (error %lu)", p.newFile.c_str(), err);
        else if (others && !p.quiet)
            UE_LOGI("identity: the key in the mod's folder belongs to another account -- it is left alone, and "
                    "the key used until now is this account's from now on");
        else if (!p.quiet)
            UE_LOGI("identity: the provisional key in %ls is this account's from now on", p.newFile.c_str());
    } else if (loaded) {
        unsigned long err = 0;
        const std::wstring aside = SetAside(p.newFile, L".provisional-", &err);
        if (aside.empty()) {
            if (!p.quiet)
                UE_LOGW("identity: the earlier key opens again, but %ls could not be set aside (error %lu) -- "
                        "the provisional key is used", p.newFile.c_str(), err);
        } else {
            std::memcpy(priv, theirs, kPrivKeyBytes);
            r.provisional = false;
            done = Move(p, OldKey{old, p.oldFile}, machine, priv, r);
            if (done && !p.quiet)
                UE_LOGI("identity: the earlier key is back; the one used meanwhile is kept as %ls", aside.c_str());
        }
    }
    ::SecureZeroMemory(theirs, sizeof(theirs));
    return done;
}

// One pass over the two places (identity_key_file.h Resolve has the order). False: a create-only write
// lost, and the places are to be read again.
bool Once(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes], Resolved& r) {
    if (p.newFile.empty()) {
        const OldKey old = ReadOld(p, machine, priv);
        if (old.read.result == ReadResult::Loaded) {
            r.outcome = Outcome::Loaded;
            r.at = old.path;
        } else {
            if (!p.quiet)
                UE_LOGW("peer_identity: there is no player data folder to use and no key to read in the mod's "
                        "folder -- a TEMPORARY identity for this session, nothing written");
            SessionOnly(priv, r, old.read.result == ReadResult::Missing ? KeyPlace::SavesFolder : PlaceOf(p, old.path));
        }
        return true;
    }
    const std::string bound = identity_crypto::BindingValue(machine);
    const KeyRead now = Read(p, p.newFile, machine, priv, !p.same);
    switch (now.result) {
    case ReadResult::Loaded:
        r.outcome = Outcome::Loaded;
        r.at = p.newFile;
        if (bound != "none" && (!now.sealed || now.bound != bound)) {
            unsigned long err = 0;
            const bool sealed = WriteKeyFile(p.newFile, priv, machine, &err, coop::atomic_file::Mode::Replace,
                                             now.provisional);
            if (sealed && !p.quiet)
                UE_LOGI("identity: sealed the key in %ls to this machine", p.newFile.c_str());
            else if (!p.quiet)
                UE_LOGW("identity: could not seal the key in %ls to this machine (error %lu) -- it is used "
                        "as it is", p.newFile.c_str(), err);
        }
        return !now.provisional || p.same || LookAgain(p, machine, priv, r);
    case ReadResult::Denied:
    case ReadResult::OwnerUnread:
    case ReadResult::Others:
    case ReadResult::Unreadable:
    case ReadResult::Unjudged:
        Locked(p, p.newFile, now, priv, r);
        return true;
    case ReadResult::Foreign:
    case ReadResult::Damaged: {
        // Never written over: set aside by name. A failed set-aside ends temporary, since a second key
        // beside the first is never made.
        unsigned long err = 0;
        const std::wstring aside = SetAside(p.newFile, L".foreign-", &err);
        if (aside.empty()) {
            if (!p.quiet)
                UE_LOGW("identity: %ls holds %s and could not be set aside (error %lu) -- a TEMPORARY identity "
                        "for this session, the file left untouched", p.newFile.c_str(), Why(now.result), err);
            SessionOnly(priv, r, PlaceOf(p, p.newFile));
            return true;
        }
        if (!p.quiet)
            UE_LOGW("identity: %ls held %s -- set aside as %ls", p.newFile.c_str(), Why(now.result),
                    aside.c_str());
        break;
    }
    case ReadResult::Missing:
        break;
    }
    if (p.same) return Mint(p, machine, priv, r);
    if (p.oldFile.empty()) {
        if (!p.quiet)
            UE_LOGW("peer_identity: the mod has no folder this session (see the paths line above), so a key "
                    "there cannot be ruled out -- a TEMPORARY identity, nothing is written");
        SessionOnly(priv, r, KeyPlace::ModFolder);
        return true;
    }
    const OldKey old = ReadOld(p, machine, priv);
    switch (old.read.result) {
    case ReadResult::Loaded:
        return Move(p, old, machine, priv, r);
    case ReadResult::Denied:
    case ReadResult::OwnerUnread:
    case ReadResult::Others:
    case ReadResult::Unreadable:
    case ReadResult::Unjudged:
        // [dev] the drill's red arm: a key that cannot be read counted as none.
        if (coop::config::ResolveFlag(::coop::config_registry::rows::keepid_mint_on_locked)) break;
        // The folder's key may be this account's or another's; the account's own is ours by its name.
        if (old.read.result == ReadResult::OwnerUnread && old.path == p.oldFile)
            return Provisional(p, machine, priv, r);
        Locked(p, old.path, old.read, priv, r);
        return true;
    case ReadResult::Foreign:
    case ReadResult::Damaged:
        if (!p.quiet)
            UE_LOGW("identity: %ls holds %s -- left as it is, a new identity is made", old.path.c_str(),
                    Why(old.read.result));
        break;
    case ReadResult::Missing:
        break;
    }
    return Mint(p, machine, priv, r);
}

}  // namespace

KeyText::~KeyText() { ::SecureZeroMemory(priv, sizeof(priv)); }

std::wstring KeyFilePath() {
    const std::wstring dir = ue_wrap::paths::ModDataDir();
    if (dir.empty()) return {};
    return dir + L"\\" + KeyFileName();
}

std::wstring AccountKeyFileName(const uint8_t* sid, size_t n) {
    if (sid == nullptr || n == 0) return {};
    uint8_t digest[32];
    if (!Sha256(sid, n, digest)) return {};
    std::wstring name = L"multivoid_identity_";
    for (char c : ToHex(digest, 8)) name.push_back(static_cast<wchar_t>(c));
    return name + L".key";
}

std::wstring AccountKeyFilePath() {
    const std::wstring dir = ue_wrap::paths::ModDataDir();
    const std::vector<uint8_t>& sid = KeyFileAcl().userSid;
    if (dir.empty()) return {};
    const std::wstring name = AccountKeyFileName(sid.data(), sid.size());
    if (name.empty()) return {};
    return dir + L"\\" + name;
}

ReadResult DeniedResult(const std::vector<uint8_t>& owner, const std::vector<uint8_t>& user) {
    if (user.empty()) return ReadResult::Denied;
    if (owner.empty()) return ReadResult::OwnerUnread;
    const PSID ownerSid = const_cast<uint8_t*>(owner.data());
    const PSID userSid = const_cast<uint8_t*>(user.data());
    if (::EqualSid(ownerSid, userSid) || ::IsWellKnownSid(ownerSid, WinBuiltinAdministratorsSid))
        return ReadResult::Denied;
    return ReadResult::Others;
}

std::wstring LockName(const std::wstring& dataDir) {
    wchar_t full[1024];
    const DWORD n = ::GetFullPathNameW(dataDir.c_str(), 1024, full, nullptr);
    if (n == 0 || n >= 1024) return {};
    std::wstring folded(full, n);
    while (!folded.empty() && folded.back() == L'\\') folded.pop_back();
    ::CharLowerBuffW(folded.data(), static_cast<DWORD>(folded.size()));
    uint8_t digest[32];
    if (!Sha256(folded.data(), folded.size() * sizeof(wchar_t), digest)) return {};
    std::wstring name = L"Local\\multivoid-identity-";
    for (char c : ToHex(digest, 16)) name.push_back(static_cast<wchar_t>(c));
    return name;
}

bool ParseKeyText(const std::string& text, KeyText& out) {
    out.sealed = false;
    out.provisional = false;
    out.bound.clear();
    bool haveKey = false, usable = false, haveBound = false;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
            line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        const std::string name = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        if (!haveKey && name == "key") {
            haveKey = true;
            usable = FromHex(value, out.priv, kPrivKeyBytes);
        } else if (!haveKey && name == "sealed") {
            haveKey = true;
            out.sealed = true;
            usable = FromHex(value, out.blob, sizeof(out.blob));
        } else if (!haveBound && name == "bound") {
            haveBound = true;
            out.bound = value;
        } else if (name == "provisional" && value == "1") {
            out.provisional = true;
        }
        Wipe(value);
        Wipe(line);
    }
    return usable;
}

Binding JudgeBinding(const std::string& fileBound, const std::string& want) {
    if (want == "none") return Binding::MachineUnknown;
    if (fileBound == want) return Binding::Match;
    if (fileBound == "none") return Binding::Rebind;
    return Binding::Foreign;
}

ReadResult Judge(const KeyText& text, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes],
                 bool boundPlainOnly) {
    const std::string want = identity_crypto::BindingValue(machineGuid);
    if (text.sealed && want == "none") return ReadResult::Unjudged;
    if (!text.sealed && boundPlainOnly) {
        if (text.bound.empty() || text.bound == "none") return ReadResult::Foreign;
        if (want == "none") return ReadResult::Unjudged;
    }
    if (JudgeBinding(text.bound, want) == Binding::Foreign) return ReadResult::Foreign;
    if (!text.sealed) {
        std::memcpy(priv, text.priv, kPrivKeyBytes);
        return ReadResult::Loaded;
    }
    switch (identity_seal::Open(text.blob, machineGuid, priv)) {
    case identity_seal::Answer::Opened:      return ReadResult::Loaded;
    case identity_seal::Answer::Damaged:     return ReadResult::Damaged;
    case identity_seal::Answer::CannotJudge: break;
    }
    return ReadResult::Unjudged;
}

KeyRead ReadKeyFile(const std::wstring& path, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes],
                    bool boundPlainOnly) {
    KeyRead r;
    if (path.empty()) return r;
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        r.error = ::GetLastError();
        if (r.error == ERROR_FILE_NOT_FOUND || r.error == ERROR_PATH_NOT_FOUND) r.result = ReadResult::Missing;
        else if (r.error == ERROR_ACCESS_DENIED)
            r.result = DeniedResult(identity_crypto::ReadOwnerSid(path), KeyFileAcl().userSid);
        else r.result = ReadResult::Unreadable;
        return r;
    }
    char buf[4096];
    DWORD n = 0;
    const bool readOk = ::ReadFile(h, buf, sizeof(buf) - 1, &n, nullptr) != 0;
    if (!readOk) r.error = ::GetLastError();
    ::CloseHandle(h);
    if (!readOk) {
        r.result = ReadResult::Unreadable;
    } else {
        std::string text(buf, n);
        KeyText parsed;
        if (ParseKeyText(text, parsed)) {
            r.sealed = parsed.sealed;
            r.bound = parsed.bound;
            r.result = Judge(parsed, machineGuid, priv, boundPlainOnly);
            r.provisional = parsed.sealed && parsed.provisional && r.result == ReadResult::Loaded;
        } else {
            r.result = ReadResult::Damaged;
        }
        Wipe(text);
    }
    ::SecureZeroMemory(buf, sizeof(buf));
    return r;
}

bool WriteKeyFile(const std::wstring& path, const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid,
                  unsigned long* errorOut, coop::atomic_file::Mode mode, bool provisional) {
    if (errorOut) *errorOut = 0;
    if (path.empty()) return false;
    std::string text = TextFor(priv, machineGuid, provisional);
    if (text.empty()) {
        if (errorOut) *errorOut = ERROR_ENCRYPTION_FAILED;
        return false;
    }
    SECURITY_DESCRIPTOR sd{};
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    const PrivateAcl& acl = KeyFileAcl();
    if (acl.ok && ::InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION) &&
        ::SetSecurityDescriptorDacl(&sd, TRUE, acl.dacl, FALSE)) {
        ::SetSecurityDescriptorControl(&sd, SE_DACL_PROTECTED, SE_DACL_PROTECTED);
        sa.lpSecurityDescriptor = &sd;
    }
    const coop::atomic_file::Result r = coop::atomic_file::Write(
        path, text, mode, coop::atomic_file::Sync::ToDisk,
        sa.lpSecurityDescriptor ? &sa : nullptr);
    Wipe(text);
    if (errorOut) *errorOut = r.error;
    return r.ok();
}

Resolved ResolveAt(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes]) {
    Resolved r;
    // A create-only write that lost reads again from the top, once: what the other writer left is used.
    if (!Once(p, machine, priv, r)) {
        r = Resolved{};
        Once(p, machine, priv, r);
    }
    // Re-applied at every load, so a file an older build wrote, or one copied here from another PC, is
    // tightened at the next boot.
    if (r.outcome == Outcome::Loaded || r.outcome == Outcome::Minted) ApplyKeyFileAcl(r.at);
    if (!p.same && !p.newFile.empty() && r.outcome == Outcome::Loaded && r.at == p.newFile && !r.provisional)
        ClearOldCopies(p, machine, priv);
    return r;
}

Resolved Resolve(uint8_t priv[kPrivKeyBytes], const std::wstring& dataDir) {
    NoteLegacy();
    std::string machine = ReadMachineGuid();
    if (identity_crypto::BindingValue(machine) == "none")
        UE_LOGW("identity: this machine's id (MachineGuid) could not be read -- plain keys are used, and a "
                "sealed one is left as it is until it reads");
    Places p;
    if (!dataDir.empty()) p.newFile = dataDir + L"\\" + KeyFileName();
    p.oldFile = KeyFilePath();
    p.account = AccountKeyFilePath();
    const std::wstring modDir = ue_wrap::paths::ModDataDir();
    std::error_code ec;
    p.same = !dataDir.empty() && !modDir.empty() && std::filesystem::equivalent(dataDir, modDir, ec);
    Resolved r;
    std::optional<LoadLock> lock;  // with no player data folder nothing is written, and none is taken
    if (!p.newFile.empty()) lock.emplace(LockName(dataDir));
    if (lock && !lock->held()) {
        UE_LOGW("identity: another game holds the lock of the key in %ls -- a TEMPORARY identity for this "
                "session, nothing written", dataDir.c_str());
        SessionOnly(priv, r, KeyPlace::Lock);
    } else {
        r = ResolveAt(p, machine, priv);
    }
    Wipe(machine);
    return r;
}

void Report(const Resolved& found, const std::string& guid, const std::string& dial) {
    // The `dial=` half is the value a joiner needs when there is no master in the loop
    // (net.host_identity), so it is printed on every ending, the ordinary one included.
    switch (found.outcome) {
    case Outcome::Loaded:
        UE_LOGI("identity: loaded %s from %ls -- dial=%s", guid.c_str(), FolderOf(found.at).c_str(),
                dial.c_str());
        break;
    case Outcome::Minted:
        UE_LOGI("identity: minted %s in %ls -- dial=%s", guid.c_str(), FolderOf(found.at).c_str(),
                dial.c_str());
        break;
    case Outcome::Unsaved:
        UE_LOGW("peer_identity: minted identity %s but could NOT write %ls (error %lu) -- this identity is "
                "TEMPORARY and your stored inventory will not be found again next launch -- dial=%s",
                guid.c_str(), found.at.empty() ? L"the key file (no folder resolved)" : found.at.c_str(),
                found.error, dial.c_str());
        break;
    case Outcome::Temporary:
        UE_LOGW("peer_identity: TEMPORARY identity %s for this session (the key file could not be read, "
                "see above) -- dial=%s", guid.c_str(), dial.c_str());
        break;
    }
}

}  // namespace coop::net::identity_key_file
