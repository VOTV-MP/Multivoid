// coop/catalog_cache/cache_files.h -- the names the cache gives its files (catalog_cache.h says the scheme) and the Win32
// steps on them. Private to coop/catalog_cache.

#pragma once

#include "coop/catalog_cache/catalog_types.h"

#include <string>
#include <string_view>
#include <vector>

namespace coop::catalog_cache::files {

// ---- names ----

std::wstring BucketOf(std::string_view name);   // "00".."1f"
std::wstring RelOf(const Key& key);             // "<bucket>\<leaf>"
std::wstring RelOf(ListFile which);             // "list.models"
bool ParseKept(std::wstring_view leaf, Key& out);
bool IsBucket(std::wstring_view folder);
bool IsListName(std::wstring_view leaf);
// `<a kept name, or with `list` a list's>.<pid>.tmp`, atomic_file's temporary.
bool ParseTemp(std::wstring_view leaf, bool list, unsigned long& pid);
bool ParseWork(std::wstring_view folder, unsigned long& pid);

// ---- the disk ----

struct Listed {
    std::wstring name;
    bool folder = false;
    bool link = false;    // a junction or a symbolic link
    bool plain = false;   // a file that is no reparse point
    uint64_t size = 0;
    uint64_t date = 0;    // last written, a FILETIME
};

std::wstring LongPath(const std::wstring& path);   // "\\?\..", empty when it cannot be made
void List(const std::wstring& folder, std::vector<Listed>& out);
bool Stat(const std::wstring& path, Listed& out);
bool IsLink(const std::wstring& path);
bool MakeFolder(const std::wstring& path);         // true when it stands
bool Delete(const std::wstring& path);             // true when no file stands there; a folder or a link is refused

enum class ReadEnd : uint8_t { Ok, Gone, TooBig, Failed };
// The whole file of at most `most` bytes; a file last written on an earlier day than `now` is written `now`.
ReadEnd ReadWhole(const std::wstring& path, size_t most, std::string& out, uint64_t now);

uint64_t Now();                  // a FILETIME
uint64_t DayOf(uint64_t date);

// A work folder's own names, then the folder. False when anything stays, or it is a link.
bool DeleteWork(const std::wstring& folder);
// DeleteOwn on the cache's own folder.
bool DeleteOwnAt(const std::wstring& root);

}  // namespace coop::catalog_cache::files
