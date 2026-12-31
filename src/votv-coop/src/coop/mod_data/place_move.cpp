// coop/mod_data/place_move.cpp -- see coop/mod_data/place_move.h.

#include "coop/mod_data/place_move.h"

#include "coop/atomic_file/private_acl.h"
#include "coop/mod_data/place_rules.h"
#include "coop/mod_data/this_pc.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cwchar>

namespace coop::place_move {
namespace {

constexpr const wchar_t* kFlat[] = {L"multivoid.ini", L"content_servers.txt", L"multivoid-players.txt",
                                    L"multivoid-lightning.txt"};
constexpr const wchar_t* kTrees[] = {L"multivoid_servers", L"coop_players"};
constexpr const wchar_t* kSkins = L"skins";
constexpr std::wstring_view kKeyStem = L"multivoid_identity";
constexpr int kDeepest = 16;

bool Is(const std::wstring& a, const wchar_t* b) { return ::_wcsicmp(a.c_str(), b) == 0; }

bool EndsWith(const std::wstring& name, const wchar_t* end) {
    const size_t n = std::wcslen(end);
    return name.size() >= n && ::_wcsicmp(name.c_str() + name.size() - n, end) == 0;
}

bool IsKeyName(const std::wstring& name) {
    return name.size() >= kKeyStem.size() && ::_wcsnicmp(name.c_str(), kKeyStem.data(), kKeyStem.size()) == 0;
}

// A symbolic link or a junction: its content is somewhere else. A cloud file's placeholder is not one.
bool IsLink(const WIN32_FIND_DATAW& fd) {
    return (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(fd.dwReserved0);
}

struct Walk {
    const std::wstring&          root;
    const std::vector<uint8_t>&  user;
    const AnothersKey&           anothers;
    Listing                      out;

    void Fail(const std::wstring& path, DWORD error) {
        out.ok = false;
        out.failed = path;
        out.error = error;
    }

    // One file of the group: its size, or whose it is when it does not open.
    void Add(const std::wstring& rel, bool key) {
        const std::wstring path = Join(root, rel);
        if (key && anothers && anothers(path)) {
            out.anothers.push_back(path);
            return;
        }
        const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                       nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD e = ::GetLastError();
            if (key && e == ERROR_ACCESS_DENIED) {
                unsigned long ownerError = 0;
                const std::vector<uint8_t> owner = coop::private_acl::ReadOwnerSid(path, ownerError);
                if (coop::private_acl::JudgeRefused(owner, ownerError, user) == coop::private_acl::Owner::Another) {
                    out.anothers.push_back(path);
                    return;
                }
            }
            Fail(path, e);
            return;
        }
        LARGE_INTEGER size{};
        const bool sized = ::GetFileSizeEx(h, &size) != 0;
        const DWORD e = sized ? 0 : ::GetLastError();
        ::CloseHandle(h);
        if (!sized) return Fail(path, e);
        out.files.push_back(File{rel, static_cast<uint64_t>(size.QuadPart), key});
    }

    // Calls `each` for every entry of the folder `rel` ("" = the root). A folder that is not there has none.
    template <typename Each>
    void Entries(const std::wstring& rel, Each each) {
        const std::wstring folder = rel.empty() ? root : Join(root, rel);
        WIN32_FIND_DATAW fd{};
        const HANDLE h = ::FindFirstFileW(Join(folder, L"*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD e = ::GetLastError();
            if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) Fail(folder, e);
            return;
        }
        do {
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L"..") continue;
            each(rel.empty() ? name : rel + L"\\" + name, name, fd);
        } while (out.ok && ::FindNextFileW(h, &fd));
        const DWORD e = ::GetLastError();
        if (out.ok && e != ERROR_NO_MORE_FILES) Fail(folder, e);
        ::FindClose(h);
    }

    void Tree(const std::wstring& rel, int depth) {
        if (depth > kDeepest) return Fail(Join(root, rel), ERROR_DIRECTORY);
        Entries(rel, [&](const std::wstring& child, const std::wstring& name, const WIN32_FIND_DATAW& fd) {
            if (IsLink(fd)) Fail(Join(root, child), ERROR_REPARSE_POINT_ENCOUNTERED);
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) Tree(child, depth + 1);
            else if (!EndsWith(name, L".tmp")) Add(child, false);
        });
    }

    void Top() {
        Entries(L"", [&](const std::wstring& rel, const std::wstring& name, const WIN32_FIND_DATAW& fd) {
            const bool folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool tree = false, skins = false, flat = false;
            if (folder) {
                for (const wchar_t* t : kTrees) tree = tree || Is(name, t);
                skins = Is(name, kSkins);
                if (!tree && !skins) return;
            } else {
                for (const wchar_t* f : kFlat) flat = flat || Is(name, f);
                if (!flat && !(IsKeyName(name) && !EndsWith(name, L".tmp"))) return;
            }
            if (IsLink(fd)) Fail(Join(root, rel), ERROR_REPARSE_POINT_ENCOUNTERED);
            else if (tree) Tree(rel, 1);
            else if (skins)
                Entries(rel, [&](const std::wstring& child, const std::wstring& leaf, const WIN32_FIND_DATAW& sfd) {
                    if ((sfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !EndsWith(leaf, L".mvskin")) return;
                    if (IsLink(sfd)) Fail(Join(root, child), ERROR_REPARSE_POINT_ENCOUNTERED);
                    else Add(child, false);
                });
            else Add(rel, !flat);
        });
    }
};

}  // namespace

Listing List(const std::wstring& folder, const std::vector<uint8_t>& user, const AnothersKey& anothers) {
    Walk walk{folder, user, anothers, {}};
    walk.Top();
    return std::move(walk.out);
}

Look LookAt(const std::wstring& folder, const std::vector<uint8_t>& user, const AnothersKey& anothers) {
    Look look;
    const Listing listing = List(folder, user, anothers);
    look.ok = listing.ok;
    const std::wstring account = coop::this_pc::AccountKeyFileName(user.data(), user.size());
    for (const File& f : listing.files) {
        ++look.count;
        look.bytes += f.bytes;
        if (f.key && (Is(f.rel, kKeyFile) || (!account.empty() && Is(f.rel, account.c_str())))) look.key = true;
    }
    look.files = look.count != 0;
    place_mark::Mark mark;
    if (place_mark::Peek(folder, mark)) look.mark = mark.says;
    return look;
}

std::wstring Join(const std::wstring& folder, const std::wstring& rel) {
    std::wstring path = folder;
    if (!path.empty() && path.back() != L'\\') path += L'\\';
    return path + rel;
}

bool ReadWhole(const std::wstring& path, std::string& out, unsigned long& error) {
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = ::GetLastError();
        return false;
    }
    LARGE_INTEGER size{};
    bool ok = ::GetFileSizeEx(h, &size) && size.QuadPart < (1ll << 30);
    if (ok) out.assign(static_cast<size_t>(size.QuadPart), '\0');
    size_t got = 0;
    while (ok && got < out.size()) {
        DWORD n = 0;
        ok = ::ReadFile(h, &out[got], static_cast<DWORD>(out.size() - got), &n, nullptr) && n != 0;
        got += n;
    }
    error = ok ? 0 : ::GetLastError();
    ::CloseHandle(h);
    return ok;
}

bool MakeFolders(const std::wstring& folder, std::vector<std::wstring>* made) {
    const DWORD a = ::GetFileAttributesW(folder.c_str());
    if (a != INVALID_FILE_ATTRIBUTES) return (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
    const size_t sep = folder.find_last_of(L'\\');
    if (sep != std::wstring::npos && sep > 2 && !MakeFolders(folder.substr(0, sep), made)) return false;
    if (!::CreateDirectoryW(folder.c_str(), nullptr)) return ::GetLastError() == ERROR_ALREADY_EXISTS;
    if (made) made->push_back(folder);
    return true;
}

std::wstring AsideFolder(const std::wstring& folder) {
    SYSTEMTIME t{};
    ::GetLocalTime(&t);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"moved-%04u%02u%02u-%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                  t.wSecond);
    const std::wstring base = Join(folder, stamp);
    std::wstring name = base;
    for (unsigned n = 2; n < 1000 && ::GetFileAttributesW(name.c_str()) != INVALID_FILE_ATTRIBUTES; ++n)
        name = base + L"-" + std::to_wstring(n);
    return name;
}

bool IsFolder(const std::wstring& path) {
    const DWORD a = ::GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool DriveThere(const std::wstring& path) {
    return path.size() >= 2 && ::GetFileAttributesW((path.substr(0, 2) + L"\\").c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool SameFolder(const std::wstring& a, const std::wstring& b) {
    const auto identity = [](const std::wstring& path, BY_HANDLE_FILE_INFORMATION& info) {
        const HANDLE h = ::CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        const bool ok = ::GetFileInformationByHandle(h, &info) != 0;
        ::CloseHandle(h);
        return ok;
    };
    BY_HANDLE_FILE_INFORMATION x{}, y{};
    return identity(a, x) && identity(b, y) && x.dwVolumeSerialNumber == y.dwVolumeSerialNumber &&
           x.nFileIndexHigh == y.nFileIndexHigh && x.nFileIndexLow == y.nFileIndexLow;
}

bool InTrees(const std::wstring& folder, const std::wstring& of) {
    return InTreeForms(place_rules::Canonical(folder), place_rules::Canonical(of));
}

bool InTreeForms(const std::wstring& at, const std::wstring& base) {
    if (base.empty()) return false;
    for (const wchar_t* tree : kTrees)
        if (place_rules::Within(at, base + L"\\" + tree)) return true;
    return false;
}

uint64_t FreeBytes(const std::wstring& folder) {
    ULARGE_INTEGER free{};
    return ::GetDiskFreeSpaceExW(folder.c_str(), &free, nullptr, nullptr) ? free.QuadPart : 0;
}

}  // namespace coop::place_move
