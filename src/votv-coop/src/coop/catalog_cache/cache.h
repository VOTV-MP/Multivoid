// coop/catalog_cache/cache.h -- one cache on one folder: its index, its scan, its writes and what goes to stay within
// its bound. The game has one, behind catalog_cache.h's functions; the selftest runs its own on a scratch folder. Private
// to coop/catalog_cache.

#pragma once

#include "coop/catalog_cache/catalog_cache.h"

#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace coop::catalog_cache {

// What a kept file gives way to.
inline constexpr uint8_t kRankLarge = 0;   // a model, its textures, a large picture: the first to go
inline constexpr uint8_t kRankSmall = 1;
inline constexpr uint8_t kRankList = 2;    // never goes

// A kept file: its place under the cache's folder, its size and the day it was last used.
struct Kept {
    std::wstring rel;
    uint64_t size = 0;
    uint64_t day = 0;
    uint8_t rank = kRankList;
};

// Which of `kept` go so that their total is within `bound`: by rank, in each the least recently used first; a list and
// `keep` never.
std::vector<std::wstring> PlanEviction(std::vector<Kept> kept, uint64_t bound, const std::wstring& keep);

// Any thread but the game's: every member may touch the disk.
class Cache {
public:
    Cache(std::wstring root, uint64_t bound);   // `root` in the long form; empty: off
    bool Read(const std::wstring& rel, size_t most, std::string& bytes);
    bool Keep(const std::wstring& rel, std::string_view bytes);
    void Drop(const std::wstring& rel);
    std::wstring MakeWorkFolder();
    Totals Count();
    void Clear();

private:
    void EnsureScanned();
    std::map<std::wstring, Kept> Walk() const;        // the folder as it stands; dead processes' leftovers are deleted
    void Trim(const std::wstring& keep);              // io_ held
    bool Reachable(const std::wstring& rel) const;    // neither the folder nor the file's own folder is a link

    const std::wstring root_;
    const uint64_t bound_;
    std::once_flag scanned_;
    std::mutex io_;   // one write or sweep at a time
    std::mutex mu_;   // the index
    std::map<std::wstring, Kept> index_;
};

}  // namespace coop::catalog_cache
