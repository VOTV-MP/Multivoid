// coop/content_store/store_files.cpp -- see store_files.h.

#include "store_files.h"

#include "coop/atomic_file/atomic_file.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>

namespace coop::content_store::files {
namespace {

constexpr size_t kNameChars = 64;
constexpr DWORD kChunkBytes = 1u << 20;

Result Fail(Step step, DWORD error) {
    Result r;
    r.failedAt = step;
    r.error = error;
    return r;
}

bool Gone(DWORD error) { return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }

int HexValue(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

uint64_t Join(DWORD high, DWORD low) { return (static_cast<uint64_t>(high) << 32) | low; }

void Fill(const WIN32_FIND_DATAW& fd, Listed& out) {
    const bool reparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    out.name = fd.cFileName;
    out.folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    out.link = reparse && IsReparseTagNameSurrogate(fd.dwReserved0);
    out.plain = !out.folder && !reparse;
    out.size = Join(fd.nFileSizeHigh, fd.nFileSizeLow);
    out.date = Join(fd.ftLastWriteTime.dwHighDateTime, fd.ftLastWriteTime.dwLowDateTime);
}

}  // namespace

std::string Describe(const Result& r) {
    static const char* const kSteps[] = {"none", "open", "info", "read", "write", "delete", "make folder", "free space"};
    char text[64];
    std::snprintf(text, sizeof(text), "%s failed (Win32 %lu)", kSteps[static_cast<size_t>(r.failedAt)], r.error);
    return text;
}

std::wstring LongPath(const std::filesystem::path& path) {
    const std::wstring in = path.native();
    if (in.empty()) return {};
    if (in.compare(0, 4, L"\\\\?\\") == 0) return in;
    const DWORD need = ::GetFullPathNameW(in.c_str(), 0, nullptr, nullptr);
    if (need == 0) return {};
    std::wstring full(need, L'\0');
    const DWORD n = ::GetFullPathNameW(in.c_str(), need, full.data(), nullptr);
    if (n == 0 || n >= need) return {};
    full.resize(n);
    while (!full.empty() && full.back() == L'\\') full.pop_back();
    if (full.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + full.substr(2);
    return L"\\\\?\\" + full;
}

std::wstring NameOf(const Id& id) {
    static const wchar_t kDigits[] = L"0123456789abcdef";
    std::wstring name;
    name.reserve(kNameChars);
    for (const uint8_t byte : id) {
        name.push_back(kDigits[byte >> 4]);
        name.push_back(kDigits[byte & 15]);
    }
    return name;
}

std::wstring FolderOf(const Id& id) { return NameOf(id).substr(0, 2); }

bool IsFolderName(std::wstring_view name) { return name.size() == 2 && HexValue(name[0]) >= 0 && HexValue(name[1]) >= 0; }

bool ParseName(std::wstring_view name, Id& out) {
    if (name.size() != kNameChars) return false;
    for (size_t i = 0; i < out.size(); ++i) {
        const int high = HexValue(name[2 * i]), low = HexValue(name[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<uint8_t>((high << 4) | low);
    }
    return true;
}

bool ParseTempName(std::wstring_view name, unsigned long& pid) {
    constexpr std::wstring_view kTail = L".tmp";
    Id id{};
    if (name.size() < kNameChars + 2 + kTail.size() || !ParseName(name.substr(0, kNameChars), id)) return false;
    if (name[kNameChars] != L'.' || name.substr(name.size() - kTail.size()) != kTail) return false;
    const std::wstring_view digits = name.substr(kNameChars + 1, name.size() - kNameChars - 1 - kTail.size());
    if (digits.empty() || digits.size() > 10) return false;
    unsigned long long value = 0;
    for (const wchar_t c : digits) {
        if (c < L'0' || c > L'9') return false;
        value = value * 10 + static_cast<unsigned>(c - L'0');
    }
    if (value > 0xFFFFFFFFull) return false;
    pid = static_cast<unsigned long>(value);
    return true;
}

void List(const std::wstring& folder, std::vector<Listed>& out) {
    out.clear();
    WIN32_FIND_DATAW fd{};
    const HANDLE h = ::FindFirstFileW((folder + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (std::wstring_view(fd.cFileName) == L"." || std::wstring_view(fd.cFileName) == L"..") continue;
        out.emplace_back();
        Fill(fd, out.back());
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
}

bool Stat(const std::wstring& path, Listed& out) {
    WIN32_FIND_DATAW fd{};
    const HANDLE h = ::FindFirstFileW(path.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    ::FindClose(h);
    Fill(fd, out);
    return true;
}

bool IsLink(const std::wstring& path) {
    Listed entry;
    return Stat(path, entry) && entry.link;
}

ReadEnd Reader::Read(const std::wstring& path, uint32_t bytes, std::vector<uint8_t>& out) {
    Close();
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return Gone(::GetLastError()) ? ReadEnd::Gone : ReadEnd::Failed;
    handle_ = h;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(h, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return ReadEnd::Failed;
    disk_ = Join(info.nFileSizeHigh, info.nFileSizeLow);
    date_ = Join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime);
    if (disk_ != bytes) return ReadEnd::OtherSize;
    out.resize(bytes);
    for (uint32_t at = 0; at < bytes;) {
        const DWORD want = bytes - at < kChunkBytes ? bytes - at : kChunkBytes;
        DWORD got = 0;
        if (!::ReadFile(h, out.data() + at, want, &got, nullptr) || got == 0) return ReadEnd::Failed;
        at += got;
    }
    return ReadEnd::Whole;
}

bool Reader::SetDate(uint64_t date) {
    if (!handle_) return false;
    FILETIME time{static_cast<DWORD>(date), static_cast<DWORD>(date >> 32)};
    return ::SetFileTime(handle_, nullptr, nullptr, &time) != 0;
}

void Reader::Close() {
    if (handle_) ::CloseHandle(handle_);
    handle_ = nullptr;
}

Result WriteNew(const std::wstring& path, const std::vector<uint8_t>& bytes, bool& stands) {
    const atomic_file::Result r =
        atomic_file::Write(path, std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()),
                           atomic_file::Mode::CreateOnly, atomic_file::Sync::Cached);
    stands = atomic_file::TargetExisted(r);
    return r.ok() ? Result{} : Fail(Step::Write, r.error);
}

Result Delete(const std::wstring& path) {
    Listed entry;
    if (!Stat(path, entry)) {
        const DWORD error = ::GetLastError();
        return Gone(error) ? Result{} : Fail(Step::Info, error);
    }
    if (entry.folder || entry.link) return Fail(Step::Delete, ERROR_ACCESS_DENIED);
    if (::DeleteFileW(path.c_str())) return {};
    const DWORD error = ::GetLastError();
    return Gone(error) ? Result{} : Fail(Step::Delete, error);
}

Result MakeFolder(const std::wstring& path) {
    if (::CreateDirectoryW(path.c_str(), nullptr)) return {};
    const DWORD error = ::GetLastError();
    return error == ERROR_ALREADY_EXISTS ? Result{} : Fail(Step::Make, error);
}

Result FreeBytes(const std::wstring& folder, uint64_t& out) {
    ULARGE_INTEGER free{};
    if (!::GetDiskFreeSpaceExW((folder + L"\\").c_str(), &free, nullptr, nullptr)) return Fail(Step::Space, ::GetLastError());
    out = free.QuadPart;
    return {};
}

Swept DeleteOwn(const std::wstring& root, const std::atomic<bool>& stop, std::vector<Id>& standing, Result& first,
                std::wstring& firstPath) {
    standing.clear();
    first = {};
    if (IsLink(root)) return Swept::Link;
    std::vector<Listed> folders, entries;
    List(root, folders);
    for (const Listed& folder : folders) {
        if (!IsFolderName(folder.name)) continue;
        if (folder.link) return Swept::Link;
        if (!folder.folder) continue;
        const std::wstring path = root + L"\\" + folder.name;
        List(path, entries);
        for (const Listed& entry : entries) {
            if (!entry.plain) continue;
            Id id{};
            unsigned long pid = 0;
            const bool kept = ParseName(entry.name, id);
            if (!kept && !ParseTempName(entry.name, pid)) continue;
            if (stop.load()) return Swept::Stopped;
            // Asked again before each delete: a link put there meanwhile would carry it out of the folder.
            if (IsLink(root) || IsLink(path)) return Swept::Link;
            const std::wstring file = path + L"\\" + entry.name;
            const Result r = Delete(file);
            if (r.ok()) continue;
            if (first.ok()) {
                first = r;
                firstPath = file;
            }
            if (kept) standing.push_back(id);
        }
    }
    return first.ok() ? Swept::All : Swept::Left;
}

uint64_t NowDate() {
    FILETIME time{};
    ::GetSystemTimePreciseAsFileTime(&time);
    return Join(time.dwHighDateTime, time.dwLowDateTime);
}

}  // namespace coop::content_store::files
