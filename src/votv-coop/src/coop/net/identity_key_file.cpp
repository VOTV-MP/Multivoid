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
#include <aclapi.h>   // SetNamedSecurityInfoW

#include <cstring>
#include <cwchar>
#include <filesystem>
#include <system_error>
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

// The files of one load.
struct Places {
    std::wstring newFile;  // "" = no player data folder: nothing is written or deleted
    std::wstring oldFile;  // "" = the mod has no folder
    std::wstring account;  // "" = cannot be named
    bool same = false;     // the player data folder is the mod's own
};

// The old place's answer, and the file that gave it.
struct OldKey {
    KeyRead read;
    std::wstring path;
};

// The mod folder's file; the account's own only when that one is missing or another account's.
OldKey ReadOld(const Places& p, const std::string& machine, uint8_t priv[kPrivKeyBytes]) {
    OldKey k{ReadKeyFile(p.oldFile, machine, priv), p.oldFile};
    const bool others = k.read.result == ReadResult::Denied;
    if (!others && k.read.result != ReadResult::Missing) return k;
    if (p.account.empty()) {
        if (others)
            UE_LOGW("peer_identity: the mod folder's key file (%ls) belongs to another account and this "
                    "account's own key file cannot be named", p.oldFile.c_str());
        return k;
    }
    if (others)
        UE_LOGI("peer_identity: the mod folder's key file (%ls) belongs to another account on this PC -- "
                "looking for this account's own key beside it", p.oldFile.c_str());
    const KeyRead own = ReadKeyFile(p.account, machine, priv);
    if (own.result != ReadResult::Missing) return OldKey{own, p.account};
    // No key of this account at the old place: another account's file is none of ours.
    k.read.result = ReadResult::Missing;
    return k;
}

const char* Why(ReadResult r) {
    switch (r) {
    case ReadResult::Denied:     return "this account may not open it";
    case ReadResult::Unreadable: return "it could not be read";
    case ReadResult::Unjudged:   return "its seal cannot be judged";
    case ReadResult::Foreign:    return "a key from another machine";
    case ReadResult::Damaged:    return "no readable key";
    case ReadResult::Loaded:
    case ReadResult::Missing:    break;
    }
    return "";
}

// A key for this session only: nothing is written.
void SessionOnly(uint8_t priv[kPrivKeyBytes], Resolved& r) {
    r.outcome = Outcome::Temporary;
    r.keyed = peer_identity::RandomBytes(priv, kPrivKeyBytes);
}

void Locked(const std::wstring& path, const KeyRead& read, uint8_t priv[kPrivKeyBytes], Resolved& r) {
    UE_LOGW("peer_identity: the key file %ls: %s (error %lu) -- a TEMPORARY identity for this session, "
            "the file left untouched: your stored inventory will be found again once it reads",
            path.c_str(), Why(read.result), read.error);
    SessionOnly(priv, r);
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
    r.error = err;
    return err != ERROR_ALREADY_EXISTS && err != ERROR_FILE_EXISTS;
}

// The old place's key to the new one: written, read back and compared, and only then the old file is
// deleted. Anything short of that leaves the old file and uses its key. False: another writer's file is
// already at the new place.
bool Move(const Places& p, const OldKey& old, const std::string& machine, const uint8_t priv[kPrivKeyBytes],
          Resolved& r) {
    unsigned long err = ERROR_ENCRYPTION_FAILED;
    r.outcome = Outcome::Loaded;
    if (identity_crypto::BindingValue(machine) != "none" &&
        WriteKeyFile(p.newFile, priv, machine, &err, coop::atomic_file::Mode::CreateOnly)) {
        uint8_t back[kPrivKeyBytes]{};
        const bool same = ReadKeyFile(p.newFile, machine, back).result == ReadResult::Loaded &&
                          std::memcmp(back, priv, kPrivKeyBytes) == 0;
        ::SecureZeroMemory(back, sizeof(back));
        if (same) {
            r.at = p.newFile;
            if (::DeleteFileW(old.path.c_str()))
                UE_LOGI("identity: moved the key from %ls to %ls", FolderOf(old.path).c_str(),
                        FolderOf(p.newFile).c_str());
            else
                UE_LOGW("identity: the key is now in %ls, but its old file %ls could not be removed (error "
                        "%lu)", FolderOf(p.newFile).c_str(), old.path.c_str(), ::GetLastError());
            return true;
        }
    } else if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) {
        return false;
    }
    UE_LOGW("identity: the key in %ls could not be moved to %ls (error %lu) -- it is used where it is, "
            "nothing deleted", old.path.c_str(), p.newFile.c_str(), err);
    r.at = old.path;
    return true;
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
            UE_LOGW("peer_identity: there is no player data folder to use and no key to read in the mod's "
                    "folder -- a TEMPORARY identity for this session, nothing written");
            SessionOnly(priv, r);
        }
        return true;
    }
    const std::string bound = identity_crypto::BindingValue(machine);
    const KeyRead now = ReadKeyFile(p.newFile, machine, priv);
    switch (now.result) {
    case ReadResult::Loaded:
        r.outcome = Outcome::Loaded;
        r.at = p.newFile;
        if (bound != "none" && (!now.sealed || now.bound != bound)) {
            unsigned long err = 0;
            if (WriteKeyFile(p.newFile, priv, machine, &err, coop::atomic_file::Mode::Replace))
                UE_LOGI("identity: sealed the key in %ls to this machine", p.newFile.c_str());
            else
                UE_LOGW("identity: could not seal the key in %ls to this machine (error %lu) -- it is used "
                        "as it is", p.newFile.c_str(), err);
        }
        return true;
    case ReadResult::Denied:
    case ReadResult::Unreadable:
    case ReadResult::Unjudged:
        Locked(p.newFile, now, priv, r);
        return true;
    case ReadResult::Foreign:
    case ReadResult::Damaged: {
        // Never written over: set aside by name. A failed set-aside ends temporary, since a second key
        // beside the first is never made.
        unsigned long err = 0;
        const std::wstring aside = SetAside(p.newFile, &err);
        if (aside.empty()) {
            UE_LOGW("identity: %ls holds %s and could not be set aside (error %lu) -- a TEMPORARY identity "
                    "for this session, the file left untouched", p.newFile.c_str(), Why(now.result), err);
            SessionOnly(priv, r);
            return true;
        }
        UE_LOGW("identity: %ls held %s -- set aside as %ls", p.newFile.c_str(), Why(now.result),
                aside.c_str());
        break;
    }
    case ReadResult::Missing:
        break;
    }
    if (p.same) return Mint(p, machine, priv, r);
    if (p.oldFile.empty()) {
        UE_LOGW("peer_identity: the mod has no folder this session (see the paths line above), so a key "
                "there cannot be ruled out -- a TEMPORARY identity, nothing is written");
        SessionOnly(priv, r);
        return true;
    }
    const OldKey old = ReadOld(p, machine, priv);
    switch (old.read.result) {
    case ReadResult::Loaded:
        return Move(p, old, machine, priv, r);
    case ReadResult::Denied:
    case ReadResult::Unreadable:
    case ReadResult::Unjudged:
        // [dev] the drill's red arm: a key that cannot be read counted as none.
        if (coop::config::ResolveFlag(::coop::config_registry::rows::keepid_mint_on_locked)) break;
        Locked(old.path, old.read, priv, r);
        return true;
    case ReadResult::Foreign:
    case ReadResult::Damaged:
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
    // A create-only write that lost reads again from the top, once: what the other writer left is used.
    if (!Once(p, machine, priv, r)) {
        r = Resolved{};
        Once(p, machine, priv, r);
    }
    // Re-applied at every load, so a file an older build wrote, or one copied here from another PC, is
    // tightened at the next boot.
    if (r.outcome == Outcome::Loaded || r.outcome == Outcome::Minted) ApplyKeyFileAcl(r.at);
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
