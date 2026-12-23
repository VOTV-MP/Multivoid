// coop/net/identity_key_file.cpp -- see coop/net/identity_key_file.h for WHY.

#include "identity_key_file.h"

#include "identity_crypto.h"
#include "coop/mod_data/legacy_note.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <aclapi.h>   // SetNamedSecurityInfoW

#include <cstring>
#include <cwchar>
#include <vector>

namespace coop::net::identity_key_file {

namespace {

using identity_crypto::FromHex;
using identity_crypto::KeyFileAcl;
using identity_crypto::PrivateAcl;
using identity_crypto::Sha256;
using identity_crypto::ToHex;

const char* kKeyFileName = "multivoid_identity.key";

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
// when it cannot be read (or is not ASCII, which a GUID never is).
std::string ReadMachineGuid() {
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

// Sets the private list on the file; reports a volume that keeps none. False says only that the
// list is not on the file: the caller keeps the file regardless, since an identity that does not
// persist is the worse outcome.
bool ApplyKeyFileAcl(const std::wstring& path) {
    const PrivateAcl& acl = KeyFileAcl();
    if (!acl.ok) {
        UE_LOGW("peer_identity: could not build the key file's access list (this account's SID "
                "or the system's was unavailable) -- %ls keeps its folder's inherited list",
                path.c_str());
        return false;
    }
    const DWORD rc = ::SetNamedSecurityInfoW(
        const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
        acl.dacl, nullptr);
    if (rc == ERROR_SUCCESS) return true;
    if (rc == ERROR_NOT_SUPPORTED || rc == ERROR_INVALID_FUNCTION) {
        UE_LOGW("peer_identity: the volume holding %ls keeps no access lists (FAT or exFAT), so "
                "every account on this PC can read the key file; an NTFS volume protects it",
                path.c_str());
        return false;
    }
    UE_LOGW("peer_identity: could not set the key file's access list on %ls (error %lu) -- it "
            "keeps its folder's inherited list", path.c_str(), static_cast<unsigned long>(rc));
    return false;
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

}  // namespace

KeyText::~KeyText() { ::SecureZeroMemory(priv, sizeof(priv)); }

Found::~Found() { Wipe(machineGuid); }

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
        else if (r.error == ERROR_ACCESS_DENIED) r.result = ReadResult::Denied;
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

Found Find(uint8_t priv[kPrivKeyBytes]) {
    NoteLegacy();
    Found f;
    f.machineGuid = ReadMachineGuid();
    const std::string bindValue = identity_crypto::BindingValue(f.machineGuid);
    if (bindValue == "none")
        UE_LOGW("identity: this machine's id (MachineGuid) could not be read -- plain keys are used and "
                "written unsealed, and a sealed one is left as it is until it reads");
    const std::wstring keyPath = KeyFilePath();
    if (keyPath.empty()) {
        UE_LOGW("peer_identity: the mod has no data folder this session (see the paths line above) -- "
                "a TEMPORARY identity, nothing is written");
        f.minted = true;
        f.temporary = true;
        return f;
    }
    const std::wstring account = AccountKeyFilePath();
    KeyRead read;
    auto temporary = [&](const std::wstring& path) {
        UE_LOGW("peer_identity: could not read the key file %ls (%s, error %lu) -- a TEMPORARY identity "
                "for this session, the file left untouched: your stored inventory will be found again "
                "once it reads", path.c_str(),
                read.result == ReadResult::Unjudged ? "its seal cannot be judged" : "it could not be opened",
                read.error);
        f.minted = true;
        f.temporary = true;
    };
    auto loaded = [&](const std::wstring& path) {
        f.loadedFrom = path;
        f.rebind = bindValue != "none" && read.bound != bindValue;
    };
    // A file that holds no key of this PC is set aside by name, never written over, and a new key goes to
    // `mintTarget`. A failed set-aside ends temporary: a second key beside the first is never made.
    auto setAside = [&](const std::wstring& path, const std::wstring& mintTarget) {
        const char* what = read.result == ReadResult::Foreign ? "a key from another machine"
                                                              : "a file that is not a readable key";
        unsigned long err = 0;
        const std::wstring aside = SetAside(path, &err);
        f.minted = true;
        if (aside.empty()) {
            UE_LOGW("identity: %s is in %ls but could not be set aside (error %lu) -- a TEMPORARY "
                    "identity for this session, the file left untouched", what, path.c_str(), err);
            f.temporary = true;
            return;
        }
        UE_LOGW("identity: %s was set aside as %ls -- a new identity is made here", what, aside.c_str());
        f.target = mintTarget;
    };
    // This account's own file: used when it loads; one that cannot be read ends temporary with nothing
    // written (never mint over a durable key a transient error hid); a missing one gives way to a new key
    // written to `mintTarget`.
    auto readAccountKey = [&](const std::wstring& mintTarget) {
        read = ReadKeyFile(account, f.machineGuid, priv);
        switch (read.result) {
        case ReadResult::Loaded:
            loaded(account);
            break;
        case ReadResult::Foreign:
        case ReadResult::Damaged:
            setAside(account, mintTarget);
            break;
        case ReadResult::Unreadable:
        case ReadResult::Denied:
        case ReadResult::Unjudged:
            temporary(account);
            break;
        case ReadResult::Missing:
            f.minted = true;
            f.target = mintTarget;
            break;
        }
    };
    read = ReadKeyFile(keyPath, f.machineGuid, priv);
    switch (read.result) {
    case ReadResult::Loaded:
        loaded(keyPath);
        break;
    case ReadResult::Foreign:
    case ReadResult::Damaged:
        setAside(keyPath, keyPath);
        break;
    case ReadResult::Denied:
        // Another account's file: this account keeps its own key beside it.
        if (account.empty()) {
            UE_LOGW("peer_identity: the mod folder's key file (%ls) belongs to another account and "
                    "this account's own key file cannot be named -- a TEMPORARY identity for this "
                    "session", keyPath.c_str());
            f.minted = true;
            f.temporary = true;
            break;
        }
        UE_LOGI("peer_identity: the mod folder's key file (%ls) belongs to another account on this "
                "PC -- using this account's own key beside it (%ls)",
                keyPath.c_str(), account.c_str());
        readAccountKey(account);
        break;
    case ReadResult::Unreadable:
    case ReadResult::Unjudged:
        temporary(keyPath);
        break;
    case ReadResult::Missing:
        // No folder key: an account whose owner deleted it keeps the identity it already has.
        readAccountKey(keyPath);
        break;
    }
    return f;
}

void Conclude(const Found& f, const uint8_t priv[kPrivKeyBytes], const std::string& guid,
              const std::string& dial) {
    if (f.minted && f.temporary) {
        // The read said why; this names the identity the session runs on, with the dial half a
        // joiner would need, so the host's log is complete even on the bad day.
        UE_LOGW("peer_identity: TEMPORARY identity %s for this session (the key file could "
                "not be read, see above) -- dial=%s", guid.c_str(), dial.c_str());
    } else if (f.minted) {
        unsigned long err = 0;
        bool written = !f.target.empty() && WriteKeyFile(f.target, priv, f.machineGuid, &err,
                                                         coop::atomic_file::Mode::CreateOnly);
        // A seal that cannot be made leaves the key plain: an identity that lasts is the better outcome.
        if (!written && err == ERROR_ENCRYPTION_FAILED)
            written = WriteKeyFile(f.target, priv, std::string(), &err, coop::atomic_file::Mode::CreateOnly);
        if (written) {
            ApplyKeyFileAcl(f.target);
            UE_LOGI("identity: minted %s in %ls -- dial=%s", guid.c_str(),
                    FolderOf(f.target).c_str(), dial.c_str());
        } else {
            // Same shape as the retired player_guid's unreadable-ini path: the session still
            // works, the identity just does not survive a restart, and saying so is the
            // difference between a puzzle and a known state. MTA refuses to start when its
            // server-id.keys cannot be read or created
            // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:758-762); a client of a
            // single-player game still plays, on a temporary identity.
            if (!f.target.empty() && (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS)) {
                // The create-only write found the file: the one failure that is a race, not a
                // folder that refuses a write.
                UE_LOGW("peer_identity: minted identity %s but another copy of the game minted "
                        "the key first (%ls); this session runs on a TEMPORARY identity, the next "
                        "launch loads that key", guid.c_str(), f.target.c_str());
            } else {
                UE_LOGW("peer_identity: minted identity %s but could NOT write %ls (error %lu) "
                        "-- this identity is TEMPORARY and your stored inventory will not be "
                        "found again next launch", guid.c_str(),
                        f.target.empty() ? L"the key file (no folder resolved)" : f.target.c_str(),
                        err);
            }
        }
    } else {
        if (f.rebind) {
            // The file said `none` (written while this machine's id could not be read) and the id
            // reads now: the same key is written back sealed to it. A failure leaves the file as it
            // was and the key in use.
            unsigned long err = 0;
            if (WriteKeyFile(f.loadedFrom, priv, f.machineGuid, &err, coop::atomic_file::Mode::Replace))
                UE_LOGI("identity: sealed the key in %ls to this machine", f.loadedFrom.c_str());
            else
                UE_LOGW("identity: could not seal the key in %ls to this machine (error %lu) -- it "
                        "is used as it is", f.loadedFrom.c_str(), err);
        }
        // Re-applied at every load, so a file an older build wrote, or one copied here from
        // another PC, is tightened at the next boot.
        ApplyKeyFileAcl(f.loadedFrom);
        // The `dial=` half is the value a joiner needs when there is no master in the loop
        // (net.host_identity), so it is printed on the ordinary path and not only on the mint.
        UE_LOGI("identity: loaded %s from %ls -- dial=%s", guid.c_str(),
                FolderOf(f.loadedFrom).c_str(), dial.c_str());
    }
}

}  // namespace coop::net::identity_key_file
