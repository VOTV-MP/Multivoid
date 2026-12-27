// coop/catalog_cache/cache_files.cpp -- see cache_files.h.

#include "cache_files.h"

#include "coop/atomic_file/atomic_file.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>

namespace coop::catalog_cache::files {
namespace {

constexpr size_t kNameHexMax = 64;   // a site's name of at most 32 bytes
constexpr DWORD kChunk = 1u << 20;
constexpr wchar_t kLetters[] = {L's', L'l', L'm', L't'};   // by Kind
const wchar_t* const kListNames[] = {L"list.models", L"list.tags", L"list.versions", L"list.state"};   // by ListFile
const wchar_t* const kWorkNames[] = {L"model.mdl", L"modelT.mdl"};

int HexValue(wchar_t c) {
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    return -1;
}

bool Decimal(std::wstring_view digits, unsigned long& out) {
    if (digits.empty() || digits.size() > 10) return false;
    unsigned long long value = 0;
    for (const wchar_t c : digits) {
        if (c < L'0' || c > L'9') return false;
        value = value * 10 + static_cast<unsigned>(c - L'0');
    }
    if (value > 0xFFFFFFFFull) return false;
    out = static_cast<unsigned long>(value);
    return true;
}

// `<stem>.<pid>.tmp`.
bool SplitTemp(std::wstring_view leaf, std::wstring_view& stem, unsigned long& pid) {
    constexpr std::wstring_view kTail = L".tmp";
    if (leaf.size() <= kTail.size() || leaf.substr(leaf.size() - kTail.size()) != kTail) return false;
    const std::wstring_view rest = leaf.substr(0, leaf.size() - kTail.size());
    const size_t dot = rest.rfind(L'.');
    if (dot == std::wstring_view::npos || dot == 0 || !Decimal(rest.substr(dot + 1), pid)) return false;
    stem = rest.substr(0, dot);
    return true;
}

bool Gone(DWORD error) { return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND; }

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

std::wstring BucketOf(std::string_view name) {
    wchar_t text[3] = {};
    std::swprintf(text, 3, L"%02x", SiteHash(name) % 32u);
    return text;
}

std::wstring RelOf(const Key& key) {
    static const wchar_t kDigits[] = L"0123456789abcdef";
    std::wstring rel = BucketOf(key.name) + L"\\";
    for (const char c : key.name) {
        const auto byte = static_cast<uint8_t>(c);
        rel.push_back(kDigits[byte >> 4]);
        rel.push_back(kDigits[byte & 15]);
    }
    wchar_t tail[24] = {};
    std::swprintf(tail, 24, L"-%llx.%lc", static_cast<unsigned long long>(key.date), kLetters[static_cast<size_t>(key.kind)]);
    return rel + tail;
}

std::wstring RelOf(ListFile which) { return kListNames[static_cast<size_t>(which)]; }

bool ParseKept(std::wstring_view leaf, Key& out) {
    const size_t dash = leaf.find(L'-');
    if (dash == std::wstring_view::npos || dash < 2 || dash > kNameHexMax || dash % 2 != 0) return false;
    if (leaf.size() < dash + 4 || leaf[leaf.size() - 2] != L'.') return false;
    const std::wstring_view date = leaf.substr(dash + 1, leaf.size() - dash - 3);
    if (date.empty() || date.size() > 16 || (date.size() > 1 && date[0] == L'0')) return false;
    Key key;
    for (size_t i = 0; i < dash; i += 2) {
        const int high = HexValue(leaf[i]), low = HexValue(leaf[i + 1]);
        if (high < 0 || low < 0) return false;
        key.name.push_back(static_cast<char>((high << 4) | low));
    }
    for (const wchar_t c : date) {
        const int digit = HexValue(c);
        if (digit < 0) return false;
        key.date = (key.date << 4) | static_cast<uint64_t>(digit);
    }
    for (size_t k = 0; k < 4; ++k) {
        if (leaf.back() != kLetters[k]) continue;
        key.kind = static_cast<Kind>(k);
        out = std::move(key);
        return true;
    }
    return false;
}

bool IsBucket(std::wstring_view folder) {
    return folder.size() == 2 && (folder[0] == L'0' || folder[0] == L'1') && HexValue(folder[1]) >= 0;
}

bool IsListName(std::wstring_view leaf) {
    for (const wchar_t* name : kListNames)
        if (leaf == name) return true;
    return false;
}

bool ParseTemp(std::wstring_view leaf, bool list, unsigned long& pid) {
    std::wstring_view stem;
    if (!SplitTemp(leaf, stem, pid)) return false;
    Key key;
    return list ? IsListName(stem) : ParseKept(stem, key);
}

bool ParseWork(std::wstring_view folder, unsigned long& pid) {
    constexpr std::wstring_view kHead = L"work-";
    if (folder.substr(0, kHead.size()) != kHead) return false;
    const std::wstring_view rest = folder.substr(kHead.size());
    const size_t dash = rest.find(L'-');
    unsigned long number = 0;
    return dash != std::wstring_view::npos && Decimal(rest.substr(0, dash), pid) && Decimal(rest.substr(dash + 1), number);
}

std::wstring LongPath(const std::wstring& path) {
    if (path.empty() || path.compare(0, 4, L"\\\\?\\") == 0) return path;
    const DWORD need = ::GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (need == 0) return {};
    std::wstring full(need, L'\0');
    const DWORD n = ::GetFullPathNameW(path.c_str(), need, full.data(), nullptr);
    if (n == 0 || n >= need) return {};
    full.resize(n);
    while (!full.empty() && full.back() == L'\\') full.pop_back();
    if (full.compare(0, 2, L"\\\\") == 0) return L"\\\\?\\UNC\\" + full.substr(2);
    return L"\\\\?\\" + full;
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

bool MakeFolder(const std::wstring& path) {
    return ::CreateDirectoryW(path.c_str(), nullptr) || ::GetLastError() == ERROR_ALREADY_EXISTS;
}

bool Delete(const std::wstring& path) {
    Listed entry;
    if (!Stat(path, entry)) return Gone(::GetLastError());
    if (entry.folder || entry.link) return false;
    return ::DeleteFileW(path.c_str()) || Gone(::GetLastError());
}

ReadEnd ReadWhole(const std::wstring& path, size_t most, std::string& out, uint64_t now) {
    out.clear();
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return Gone(::GetLastError()) ? ReadEnd::Gone : ReadEnd::Failed;
    struct Closed {
        HANDLE h;
        ~Closed() { ::CloseHandle(h); }
    } closed{h};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(h, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return ReadEnd::Failed;
    const uint64_t size = Join(info.nFileSizeHigh, info.nFileSizeLow);
    if (size > most) return ReadEnd::TooBig;
    out.resize(static_cast<size_t>(size));
    for (size_t at = 0; at < out.size();) {
        const DWORD want = out.size() - at < kChunk ? static_cast<DWORD>(out.size() - at) : kChunk;
        DWORD got = 0;
        if (!::ReadFile(h, out.data() + at, want, &got, nullptr) || got == 0) {
            out.clear();
            return ReadEnd::Failed;
        }
        at += got;
    }
    if (DayOf(Join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime)) != DayOf(now)) {
        const FILETIME time{static_cast<DWORD>(now), static_cast<DWORD>(now >> 32)};
        ::SetFileTime(h, nullptr, nullptr, &time);
    }
    return ReadEnd::Ok;
}

uint64_t Now() {
    FILETIME time{};
    ::GetSystemTimeAsFileTime(&time);
    return Join(time.dwHighDateTime, time.dwLowDateTime);
}

uint64_t DayOf(uint64_t date) { return date / (24ull * 3600ull * 10000000ull); }

bool DeleteWork(const std::wstring& folder) {
    if (IsLink(folder)) return false;
    std::vector<Listed> entries;
    List(folder, entries);
    for (const Listed& entry : entries) {
        if (!entry.plain) continue;
        std::wstring_view stem = entry.name;
        unsigned long pid = 0;
        SplitTemp(entry.name, stem, pid);   // a temporary of one of the names goes as the name does
        for (const wchar_t* name : kWorkNames)
            if (stem == name) Delete(folder + L"\\" + entry.name);
    }
    return ::RemoveDirectoryW(folder.c_str()) || Gone(::GetLastError());
}

bool DeleteOwnAt(const std::wstring& root) {
    Listed top;
    if (!Stat(root, top)) return Gone(::GetLastError());
    if (top.link) return false;
    if (!top.folder) return true;
    const unsigned long self = ::GetCurrentProcessId();
    bool all = true;
    // Asked again before each delete: a link put there meanwhile would carry it out of the folder.
    const auto drop = [&root, &all](const std::wstring& folder, const std::wstring& name) {
        if (IsLink(root) || IsLink(folder) || !Delete(folder + L"\\" + name)) all = false;
    };
    // A temporary another running game writes is left to it.
    const auto temp = [self, &all, &drop](const std::wstring& folder, const std::wstring& name, unsigned long pid) {
        if (pid != self && atomic_file::ProcessRunning(pid)) all = false;
        else drop(folder, name);
    };
    std::vector<Listed> entries, inside;
    List(root, entries);
    for (const Listed& entry : entries) {
        const std::wstring path = root + L"\\" + entry.name;
        unsigned long pid = 0;
        if (entry.plain) {
            if (IsListName(entry.name)) drop(root, entry.name);
            else if (ParseTemp(entry.name, true, pid)) temp(root, entry.name, pid);
        } else if (IsBucket(entry.name)) {
            if (entry.link) return false;
            if (!entry.folder) continue;
            List(path, inside);
            for (const Listed& file : inside) {
                if (!file.plain) continue;
                Key key;
                if (ParseKept(file.name, key)) drop(path, file.name);
                else if (ParseTemp(file.name, false, pid)) temp(path, file.name, pid);
            }
        } else if (ParseWork(entry.name, pid)) {
            if (entry.link) return false;
            if (!entry.folder) continue;
            if (atomic_file::ProcessRunning(pid) || !DeleteWork(path)) all = false;
        }
    }
    return all;
}

}  // namespace coop::catalog_cache::files
