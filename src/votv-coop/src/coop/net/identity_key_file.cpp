// coop/net/identity_key_file.cpp -- see coop/net/identity_key_file.h for WHY.

#include "identity_key_file.h"

#include "identity_crypto.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/mod_data/data_place.h"
#include "coop/mod_data/legacy_note.h"
#include "coop/net/machine_id.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstring>
#include <cwchar>
#include <optional>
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

// How long a load waits for another game's load over the same folder.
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

// This machine's id (coop/net/machine_id.h); none under [dev] keepid_noid.
std::string ReadMachineGuid() {
    if (coop::config::ResolveFlag(::coop::config_registry::rows::keepid_noid)) return {};
    return machine_id::Read();
}

// Renames `path` to `<path>.foreign-<UTC yyyymmddThhmmssmmmZ>`, `-<n>` appended while that name is
// taken. Returns the new file's name (no folder), or empty with `errorOut` set when the rename failed:
// the key stays where it was, so a failed set-aside never leaves two keys.
std::wstring SetAside(const std::wstring& path, unsigned long* errorOut) {
    SYSTEMTIME t{};
    ::GetSystemTime(&t);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"%04u%02u%02uT%02u%02u%02u%03uZ", static_cast<unsigned>(t.wYear),
                  static_cast<unsigned>(t.wMonth), static_cast<unsigned>(t.wDay),
                  static_cast<unsigned>(t.wHour), static_cast<unsigned>(t.wMinute),
                  static_cast<unsigned>(t.wSecond), static_cast<unsigned>(t.wMilliseconds));
    const std::wstring base = path + L".foreign-" + stamp;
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
std::string TextFor(const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid) {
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
    }
    text += "\nbound=" + bound + "\n";
    return text;
}

// A file of one load: a selftest's answer may stand for a refused open of it.
KeyRead Read(const KeyFiles& f, const std::wstring& path, const std::string& machine, uint8_t priv[kPrivKeyBytes]) {
    if (f.refused)
        if (const std::optional<ReadResult> answer = f.refused(path))
            return KeyRead{*answer, false, {}, ERROR_ACCESS_DENIED};
    return ReadKeyFile(path, machine, priv);
}

// What the load found: the answer, the file that gave it, and the file a new key would take.
struct Found {
    KeyRead read;
    std::wstring path;
    std::wstring mintAt;
};

// The folder's key; this account's own beside it when that one is missing or another account's.
Found Find(const KeyFiles& f, const std::string& machine, uint8_t priv[kPrivKeyBytes]) {
    Found found{Read(f, f.key, machine, priv), f.key, f.key};
    const bool others = found.read.result == ReadResult::Others;
    if (!others && found.read.result != ReadResult::Missing) return found;
    if (f.account.empty()) {
        if (others && !f.quiet)
            UE_LOGW("peer_identity: the mod folder's key file (%ls) belongs to another account and this "
                    "account's own key file cannot be named", f.key.c_str());
        return found;
    }
    if (others && !f.quiet)
        UE_LOGI("peer_identity: the mod folder's key file (%ls) belongs to another account on this PC -- "
                "looking for this account's own key beside it", f.key.c_str());
    const KeyRead own = Read(f, f.account, machine, priv);
    // Another account's file is never written over; a missing one gives way only to a key that is there.
    if (others) found.mintAt = f.account;
    if (others || own.result != ReadResult::Missing) {
        found.read = own;
        found.path = f.account;
    }
    return found;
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
KeyPlace PlaceOf(const KeyFiles& f, const std::wstring& path) {
    return path == f.account ? KeyPlace::AccountFile : KeyPlace::ModFolder;
}

// A key for this session only: nothing is written. `where` names what failed.
void SessionOnly(uint8_t priv[kPrivKeyBytes], Resolved& r, KeyPlace where) {
    r.outcome = Outcome::Temporary;
    r.where = where;
    r.keyed = peer_identity::RandomBytes(priv, kPrivKeyBytes);
}

void Locked(const KeyFiles& f, const std::wstring& path, const KeyRead& read, uint8_t priv[kPrivKeyBytes],
            Resolved& r) {
    if (!f.quiet)
        UE_LOGW("peer_identity: the key file %ls: %s (error %lu) -- a TEMPORARY identity for this session, "
                "the file left untouched: your stored inventory will be found again once it reads",
                path.c_str(), Why(read.result), read.error);
    SessionOnly(priv, r, PlaceOf(f, path));
}

// A new key at `path`, sealed; plain when the seal cannot be made, and the next load that can seal
// does. False: the create-only write found a file there.
bool Mint(const KeyFiles& f, const std::wstring& path, const std::string& machine, uint8_t priv[kPrivKeyBytes],
          Resolved& r) {
    r.keyed = peer_identity::RandomBytes(priv, kPrivKeyBytes);
    if (!r.keyed) return true;
    r.outcome = Outcome::Minted;
    r.at = path;
    unsigned long err = 0;
    bool written = WriteKeyFile(path, priv, machine, &err, coop::atomic_file::Mode::CreateOnly);
    if (!written && err == ERROR_ENCRYPTION_FAILED)
        written = WriteKeyFile(path, priv, std::string(), &err, coop::atomic_file::Mode::CreateOnly);
    if (written) return true;
    // MTA refuses to start when its server-id.keys cannot be read or created
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:758-762); a client of a
    // single-player game still plays, on a key that does not outlast the session.
    r.outcome = Outcome::Unsaved;
    r.where = PlaceOf(f, path);
    r.error = err;
    return err != ERROR_ALREADY_EXISTS && err != ERROR_FILE_EXISTS;
}

// One pass over the files (identity_key_file.h Resolve has the order). False: a create-only write
// lost, and the files are to be read again.
bool LoadOnce(const KeyFiles& f, const std::string& machine, uint8_t priv[kPrivKeyBytes], Resolved& r) {
    if (f.key.empty()) {
        if (!f.quiet)
            UE_LOGW("peer_identity: the mod has no folder this session (see the paths line above) -- a "
                    "TEMPORARY identity, nothing is written");
        SessionOnly(priv, r, KeyPlace::ModFolder);
        return true;
    }
    const std::string bound = identity_crypto::BindingValue(machine);
    const Found found = Find(f, machine, priv);
    switch (found.read.result) {
    case ReadResult::Loaded:
        r.outcome = Outcome::Loaded;
        r.at = found.path;
        if (bound != "none" && (!found.read.sealed || found.read.bound != bound)) {
            unsigned long err = 0;
            const bool sealed = WriteKeyFile(found.path, priv, machine, &err, coop::atomic_file::Mode::Replace);
            if (sealed && !f.quiet)
                UE_LOGI("identity: sealed the key in %ls to this machine", found.path.c_str());
            else if (!f.quiet)
                UE_LOGW("identity: could not seal the key in %ls to this machine (error %lu) -- it is used "
                        "as it is", found.path.c_str(), err);
        }
        return true;
    case ReadResult::Denied:
    case ReadResult::OwnerUnread:
    case ReadResult::Others:
    case ReadResult::Unreadable:
    case ReadResult::Unjudged:
        Locked(f, found.path, found.read, priv, r);
        return true;
    case ReadResult::Foreign:
    case ReadResult::Damaged: {
        // Never written over: set aside by name. A failed set-aside ends temporary, since a second key
        // beside the first is never made.
        unsigned long err = 0;
        const std::wstring aside = SetAside(found.path, &err);
        if (aside.empty()) {
            if (!f.quiet)
                UE_LOGW("identity: %ls holds %s and could not be set aside (error %lu) -- a TEMPORARY identity "
                        "for this session, the file left untouched", found.path.c_str(), Why(found.read.result),
                        err);
            SessionOnly(priv, r, PlaceOf(f, found.path));
            return true;
        }
        if (!f.quiet)
            UE_LOGW("identity: %ls held %s -- set aside as %ls", found.path.c_str(), Why(found.read.result),
                    aside.c_str());
        break;
    }
    case ReadResult::Missing:
        break;
    }
    return Mint(f, found.mintAt, machine, priv, r);
}

}  // namespace

KeyText::~KeyText() { ::SecureZeroMemory(priv, sizeof(priv)); }

std::wstring KeyFilePath() {
    const std::wstring& dir = coop::data_place::PersonalDir();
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
    const std::wstring& dir = coop::data_place::PersonalDir();
    const std::vector<uint8_t>& sid = KeyFileAcl().userSid;
    if (dir.empty()) return {};
    const std::wstring name = AccountKeyFileName(sid.data(), sid.size());
    if (name.empty()) return {};
    return dir + L"\\" + name;
}

ReadResult DeniedResult(const std::vector<uint8_t>& owner, unsigned long ownerError,
                        const std::vector<uint8_t>& user) {
    if (user.empty()) return ReadResult::Denied;
    // A file's owner may always read who its owner is, so a refusal of that too says the file is another account's.
    if (owner.empty()) return ownerError == ERROR_ACCESS_DENIED ? ReadResult::Others : ReadResult::OwnerUnread;
    const PSID ownerSid = const_cast<uint8_t*>(owner.data());
    const PSID userSid = const_cast<uint8_t*>(user.data());
    if (::EqualSid(ownerSid, userSid) || ::IsWellKnownSid(ownerSid, WinBuiltinAdministratorsSid))
        return ReadResult::Denied;
    return ReadResult::Others;
}

std::wstring LockName(const std::wstring& folder) {
    wchar_t full[1024];
    const DWORD n = ::GetFullPathNameW(folder.c_str(), 1024, full, nullptr);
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

ReadResult Judge(const KeyText& text, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes]) {
    const std::string want = identity_crypto::BindingValue(machineGuid);
    if (text.sealed && want == "none") return ReadResult::Unjudged;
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

KeyRead ReadKeyFile(const std::wstring& path, const std::string& machineGuid, uint8_t priv[kPrivKeyBytes]) {
    KeyRead r;
    if (path.empty()) return r;
    HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        r.error = ::GetLastError();
        if (r.error == ERROR_FILE_NOT_FOUND || r.error == ERROR_PATH_NOT_FOUND) r.result = ReadResult::Missing;
        else if (r.error == ERROR_ACCESS_DENIED) {
            unsigned long ownerError = ERROR_SUCCESS;
            const std::vector<uint8_t> owner = identity_crypto::ReadOwnerSid(path, ownerError);
            r.result = DeniedResult(owner, ownerError, KeyFileAcl().userSid);
        } else r.result = ReadResult::Unreadable;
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
            r.result = Judge(parsed, machineGuid, priv);
        } else {
            r.result = ReadResult::Damaged;
        }
        Wipe(text);
    }
    ::SecureZeroMemory(buf, sizeof(buf));
    return r;
}

bool WriteKeyFile(const std::wstring& path, const uint8_t priv[kPrivKeyBytes], const std::string& machineGuid,
                  unsigned long* errorOut, coop::atomic_file::Mode mode) {
    if (errorOut) *errorOut = 0;
    if (path.empty()) return false;
    std::string text = TextFor(priv, machineGuid);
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

Resolved ResolveAt(const KeyFiles& f, const std::string& machine, uint8_t priv[kPrivKeyBytes]) {
    Resolved r;
    // A create-only write that lost reads again from the top, once: what the other writer left is used.
    if (!LoadOnce(f, machine, priv, r)) {
        r = Resolved{};
        LoadOnce(f, machine, priv, r);
    }
    // Re-applied at every load, so a file an older build wrote, or one copied here from another PC, is
    // tightened at the next boot.
    if (r.outcome == Outcome::Loaded || r.outcome == Outcome::Minted) ApplyKeyFileAcl(r.at);
    // A temporary a dead game left behind holds key bytes.
    if (r.outcome == Outcome::Loaded)
        for (const std::wstring* path : {&f.key, &f.account})
            if (!path->empty()) coop::atomic_file::RemoveLeftovers(FolderOf(*path), LeafOf(*path));
    return r;
}

Resolved Resolve(uint8_t priv[kPrivKeyBytes]) {
    NoteLegacy();
    std::string machine = ReadMachineGuid();
    if (identity_crypto::BindingValue(machine) == "none")
        UE_LOGW("identity: this machine's id (MachineGuid) could not be read -- plain keys are used, and a "
                "sealed one is left as it is until it reads");
    KeyFiles f;
    f.key = KeyFilePath();
    f.account = AccountKeyFilePath();
    Resolved r;
    std::optional<LoadLock> lock;  // with no mod folder nothing is written, and none is taken
    if (!f.key.empty()) lock.emplace(LockName(coop::data_place::PersonalDir()));
    if (lock && !lock->held()) {
        UE_LOGW("identity: another game holds the lock of the key in %ls -- a TEMPORARY identity for this "
                "session, nothing written", FolderOf(f.key).c_str());
        SessionOnly(priv, r, KeyPlace::Lock);
    } else {
        r = ResolveAt(f, machine, priv);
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
