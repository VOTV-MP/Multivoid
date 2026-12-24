// coop/printer_model/model_tree.cpp -- see coop/printer_model/model_tree.h.

#include "coop/printer_model/model_tree.h"

#include "coop/atomic_file/atomic_file.h"

#include <windows.h>

#include <string>
#include <string_view>

namespace coop::printer_model {
namespace {

namespace fs = std::filesystem;

constexpr const wchar_t* kLockName = L"lock";

// The `\\?\` form of an absolute path, for our own file calls.
std::wstring Long(const fs::path& path) {
    std::wstring s = path.lexically_normal().make_preferred().native();
    while (!s.empty() && s.back() == L'\\') s.pop_back();
    if (s.rfind(L"\\\\?\\", 0) == 0) return s;
    if (s.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + s.substr(2);
    return L"\\\\?\\" + s;
}

// The length of the file at `path`, 0 when there is none.
uint64_t SizeAt(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return 0;
    return (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}

bool Make(const std::wstring& folder) {
    return ::CreateDirectoryW(folder.c_str(), nullptr) || ::GetLastError() == ERROR_ALREADY_EXISTS;
}

// Removes what `folder` holds, `keep` apart; a link goes as the link it is. False when something stayed. `freed` takes the
// bytes of the files that went.
bool ClearFolder(const std::wstring& folder, std::wstring_view keep, uint64_t* freed = nullptr) {
    WIN32_FIND_DATAW fd{};
    const HANDLE h = ::FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool whole = true;
    do {
        const std::wstring_view name = fd.cFileName;
        if (name == L"." || name == L".." || name == keep) continue;
        const std::wstring path = folder + L"\\" + fd.cFileName;
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            if (!::DeleteFileW(path.c_str())) whole = false;
            else if (freed) *freed += (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            continue;
        }
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && !ClearFolder(path, {}, freed)) whole = false;
        if (!::RemoveDirectoryW(path.c_str())) whole = false;
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return whole;
}

}  // namespace

std::wstring HexName(const uint8_t* id, size_t bytes) {
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring name;
    for (size_t i = 0; i < bytes; ++i) {
        name.push_back(kHex[id[i] >> 4]);
        name.push_back(kHex[id[i] & 15]);
    }
    return name;
}

void Tree::Sweep(const fs::path& root) {
    const std::wstring base = Long(root);
    WIN32_FIND_DATAW fd{};
    const HANDLE h = ::FindFirstFileW((base + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring_view name = fd.cFileName;
        if (name == L"." || name == L".." || !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        const std::wstring folder = base + L"\\" + fd.cFileName;
        const std::wstring lock = folder + L"\\" + kLockName;
        const HANDLE held = ::CreateFileW(lock.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (held == INVALID_HANDLE_VALUE) {
            // A living owner holds it. With no lock at all, only an empty folder goes.
            if (::GetLastError() == ERROR_FILE_NOT_FOUND) ::RemoveDirectoryW(folder.c_str());
            continue;
        }
        const bool whole = ClearFolder(folder, kLockName);
        ::CloseHandle(held);
        if (whole && ::DeleteFileW(lock.c_str())) ::RemoveDirectoryW(folder.c_str());
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
}

bool Tree::Open(const fs::path& root) {
    if (lock_) return true;
    const fs::path folder = root / std::to_wstring(::GetCurrentProcessId());
    // Twice: another process's sweep may remove the folder while it is still empty and unlocked.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!Make(Long(root)) || !Make(Long(folder))) return false;
        const DWORD attributes = ::GetFileAttributesW(Long(folder).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const HANDLE h = ::CreateFileW((Long(folder) + L"\\" + kLockName).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        lock_ = h;
        folder_ = folder;
        Empty();  // what an earlier process of this id may have left
        return true;
    }
    return false;
}

bool Tree::Write(const fs::path& rel, const std::vector<uint8_t>& bytes) {
    if (!lock_ || (folder_ / rel).native().size() > kTreeMaxPathChars) return false;
    const std::wstring path = Long(folder_ / rel);
    // A file written again replaces itself: it counts once.
    const uint64_t old = SizeAt(path);
    const uint64_t others = old < bytes_ ? bytes_ - old : 0;
    if (others + bytes.size() > kTreeMaxBytes) return false;
    ULARGE_INTEGER free{};
    if (!::GetDiskFreeSpaceExW((Long(folder_) + L"\\").c_str(), &free, nullptr, nullptr) ||
        free.QuadPart < bytes.size() + kTreeKeepFreeBytes)
        return false;
    if (!MakeParents(rel)) return false;
    const coop::atomic_file::Result r = coop::atomic_file::Write(
        fs::path(path), std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
        coop::atomic_file::Mode::Replace, coop::atomic_file::Sync::Cached);
    if (!r.ok()) return false;
    bytes_ = others + bytes.size();
    return true;
}

bool Tree::Read(const fs::path& rel, uint32_t size, std::vector<uint8_t>& out) const {
    if (!lock_) return false;
    const HANDLE h = ::CreateFileW(Long(folder_ / rel).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER disk{};
    bool whole = ::GetFileSizeEx(h, &disk) && disk.QuadPart == size;
    if (whole) out.resize(size);
    for (uint32_t at = 0; whole && at < size;) {
        DWORD got = 0;
        whole = ::ReadFile(h, out.data() + at, size - at, &got, nullptr) && got != 0;
        at += got;
    }
    ::CloseHandle(h);
    return whole;
}

void Tree::Remove(const fs::path& rel) {
    if (!lock_) return;
    const std::wstring path = Long(folder_ / rel);
    const uint64_t size = SizeAt(path);
    if (!::DeleteFileW(path.c_str())) return;
    bytes_ -= size < bytes_ ? size : bytes_;
}

bool Tree::MakeParents(const fs::path& rel) {
    fs::path at = folder_;
    for (const fs::path& part : rel.parent_path()) {
        at /= part;
        if (!Make(Long(at))) return false;
    }
    return true;
}

bool Tree::Exists(const fs::path& rel) const {
    return lock_ && ::GetFileAttributesW(Long(folder_ / rel).c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool Tree::Publish(const fs::path& from, const fs::path& to) {
    return lock_ && MakeParents(to) && ::MoveFileExW(Long(folder_ / from).c_str(), Long(folder_ / to).c_str(), 0);
}

void Tree::DropFolder(const fs::path& rel) {
    if (!lock_ || rel.empty()) return;
    const std::wstring path = Long(folder_ / rel);
    const DWORD attributes = ::GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return;
    uint64_t freed = 0;
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) ClearFolder(path, {}, &freed);
    ::RemoveDirectoryW(path.c_str());
    bytes_ -= freed < bytes_ ? freed : bytes_;
}

void Tree::Empty() {
    if (!lock_) return;
    ClearFolder(Long(folder_), kLockName);
    bytes_ = 0;
}

void Tree::Close() {
    if (lock_) ::CloseHandle(lock_);
    lock_ = nullptr;
    folder_.clear();
    bytes_ = 0;
}

}  // namespace coop::printer_model
