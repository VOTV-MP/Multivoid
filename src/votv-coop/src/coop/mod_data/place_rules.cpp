// coop/mod_data/place_rules.cpp -- see coop/mod_data/place_rules.h.

#include "coop/mod_data/place_rules.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/paths.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cwchar>

namespace coop::place_rules {
namespace {

constexpr DWORD kPathCap = 32768;

std::wstring Backslashed(std::wstring p) {
    for (wchar_t& c : p)
        if (c == L'/') c = L'\\';
    return p;
}

std::wstring Full(const std::wstring& path) {
    std::wstring out(kPathCap, L'\0');
    const DWORD n = ::GetFullPathNameW(path.c_str(), kPathCap, out.data(), nullptr);
    if (n == 0 || n >= kPathCap) return {};
    out.resize(n);
    while (out.size() > 3 && out.back() == L'\\') out.pop_back();  // a drive's root keeps its backslash
    return out;
}

// The folder above; `X:\` above a top-level name, and `X:\` above itself.
std::wstring Above(const std::wstring& full) {
    const size_t sep = full.find_last_of(L'\\');
    if (sep == std::wstring::npos) return full;
    if (sep <= 2) return full.substr(0, 2) + L"\\";
    return full.substr(0, sep);
}

// The long form of the part of `full` that exists, the rest as it stands.
std::wstring LongNames(const std::wstring& full) {
    std::wstring head = full;
    std::wstring tail;
    for (;;) {
        std::wstring out(kPathCap, L'\0');
        const DWORD n = ::GetLongPathNameW(head.c_str(), out.data(), kPathCap);
        if (n != 0 && n < kPathCap) {
            out.resize(n);
            while (!out.empty() && out.back() == L'\\') out.pop_back();
            return out + tail;
        }
        const size_t sep = head.find_last_of(L'\\');
        if (sep == std::wstring::npos || sep + 1 == head.size()) return full;
        tail.insert(0, head.substr(sep));
        head.resize(sep <= 2 ? sep + 1 : sep);
    }
}

// The nearest of `full` and the folders above it that exists; "" when none does or one cannot be asked.
// `directory` is false when what exists is a file.
std::wstring Nearest(const std::wstring& full, bool& directory) {
    std::wstring at = full;
    for (;;) {
        const DWORD a = ::GetFileAttributesW(at.c_str());
        if (a != INVALID_FILE_ATTRIBUTES) {
            directory = (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
            return at;
        }
        const DWORD e = ::GetLastError();
        if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) return {};
        const std::wstring up = Above(at);
        if (up == at) return {};
        at = up;
    }
}

// Writes a file and removes it: in the folder when it is there, else in a folder made for the test beside
// where it would be made.
bool CanWrite(const std::wstring& full) {
    bool directory = false;
    const std::wstring there = Nearest(full, directory);
    if (there.empty() || !directory) return false;
    const std::wstring name = L"multivoid.write-test." + std::to_wstring(::GetCurrentProcessId());
    const bool made = ::_wcsicmp(there.c_str(), full.c_str()) != 0;
    std::wstring folder = there;
    if (!folder.empty() && folder.back() == L'\\') folder.pop_back();
    if (made) {
        folder += L"\\" + name;
        if (!::CreateDirectoryW(folder.c_str(), nullptr) && ::GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    const std::wstring file = folder + L"\\" + name + L".tmp";
    ::DeleteFileW(file.c_str());
    const bool wrote =
        atomic_file::Write(file, "x", atomic_file::Mode::CreateOnly, atomic_file::Sync::Cached).ok();
    if (wrote) ::DeleteFileW(file.c_str());
    if (made) ::RemoveDirectoryW(folder.c_str());
    return wrote;
}

std::wstring Env(const wchar_t* name) {
    std::wstring out(kPathCap, L'\0');
    const DWORD n = ::GetEnvironmentVariableW(name, out.data(), kPathCap);
    if (n == 0 || n >= kPathCap) return {};
    out.resize(n);
    return out;
}

// The profile of the manager whose shimloader started the game. Its mod folder is
// `<profile>\shimloader\mod` (reference/unreal-shimloader src/lib.rs); any other layout answers the folder
// above the mod folder.
std::wstring ManagerProfile() {
    const std::wstring mods = Canonical(Env(L"SHIMLOADER_MOD_DIR"));
    if (mods.empty()) return {};
    constexpr wchar_t kTail[] = L"\\shimloader\\mod";
    constexpr size_t kTailLen = sizeof(kTail) / sizeof(kTail[0]) - 1;
    if (mods.size() > kTailLen && mods.compare(mods.size() - kTailLen, kTailLen, kTail) == 0)
        return mods.substr(0, mods.size() - kTailLen);
    return Above(mods);
}

}  // namespace

Surroundings Here() {
    Surroundings at;
    at.game = ue_wrap::paths::GameDir();
    at.package = ue_wrap::paths::ModDataDir();
    at.profile = ManagerProfile();
    return at;
}

Refusal CheckForm(const std::wstring& path) {
    const std::wstring p = Backslashed(path);
    if (p.size() >= 2 && p[0] == L'\\' && p[1] == L'\\') return Refusal::Network;
    const bool letter = p.size() >= 3 && ((p[0] >= L'a' && p[0] <= L'z') || (p[0] >= L'A' && p[0] <= L'Z'));
    if (!letter || p[1] != L':' || p[2] != L'\\') return Refusal::NotAPath;
    for (size_t i = 3; i < p.size(); ++i)
        if (p[i] < 0x20 || std::wcschr(L"<>:\"|?*", p[i]) != nullptr) return Refusal::NotAPath;
    return Refusal::None;
}

std::wstring Canonical(const std::wstring& path) {
    if (path.empty()) return {};
    std::wstring full = Full(Backslashed(path));
    if (full.empty()) return {};
    full = LongNames(full);
    while (!full.empty() && full.back() == L'\\') full.pop_back();
    ::CharLowerBuffW(full.data(), static_cast<DWORD>(full.size()));
    return full;
}

bool Within(const std::wstring& path, const std::wstring& folder) {
    if (path.empty() || folder.empty() || path.size() < folder.size()) return false;
    return path.compare(0, folder.size(), folder) == 0 &&
           (path.size() == folder.size() || path[folder.size()] == L'\\');
}

Verdict Check(const std::wstring& path, const Surroundings& at) {
    Verdict v;
    v.refusal = CheckForm(path);
    if (v.refusal != Refusal::None) return v;
    const std::wstring full = Full(Backslashed(path));
    // A reserved device name (`C:\x\CON`) has a `\\.\` full form.
    if (full.empty() || CheckForm(full + L"\\") != Refusal::None) {
        v.refusal = Refusal::NotAPath;
        return v;
    }
    const std::wstring root = full.substr(0, 2) + L"\\";
    if (::GetDriveTypeW(root.c_str()) == DRIVE_NO_ROOT_DIR) {
        v.refusal = Refusal::NoDrive;
        return v;
    }
    const std::wstring form = Canonical(full);
    if (Within(form, Canonical(at.game))) v.refusal = Refusal::InsideGame;
    else if (Within(form, Canonical(at.profile)) || Within(form, Canonical(at.package))) v.refusal = Refusal::InsideManager;
    else if (full.size() > at.longest) v.refusal = Refusal::TooLong;
    else if (!CanWrite(full)) v.refusal = Refusal::NotWritable;
    if (v.refusal != Refusal::None) return v;
    bool directory = false;
    const std::wstring there = Nearest(full, directory);
    v.noAccessLists = !there.empty() && !atomic_file::VolumeKeepsAcls(there);
    return v;
}

const char* Name(Refusal r) {
    switch (r) {
    case Refusal::None:          return "none";
    case Refusal::NotAPath:      return "not a path";
    case Refusal::Network:       return "network";
    case Refusal::NoDrive:       return "no drive";
    case Refusal::InsideGame:    return "inside the game";
    case Refusal::InsideManager: return "inside the mod manager";
    case Refusal::TooLong:       return "too long";
    case Refusal::NotWritable:   return "not writable";
    }
    return "?";
}

}  // namespace coop::place_rules
