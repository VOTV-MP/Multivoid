// coop/catalog_cache/catalog_cache.cpp -- the game's one cache (cache.h), behind catalog_cache.h's functions.

#include "coop/catalog_cache/catalog_cache.h"

#include "cache.h"
#include "cache_files.h"

#include "coop/mod_data/data_place.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <exception>
#include <system_error>
#include <thread>
#include <utility>

namespace coop::catalog_cache {
namespace {

std::wstring RootOf(const std::wstring& downloadedDir) {
    const std::wstring dir = files::LongPath(downloadedDir);
    return dir.empty() ? std::wstring() : dir + L"\\catalog";
}

// Made once and never destroyed: a thread of its own or of the catalog may still be at work when the process ends.
Cache& Game() {
    static Cache* const cache = new Cache(RootOf(coop::data_place::DownloadedDir()), kBound);
    return *cache;
}

}  // namespace

uint32_t SiteHash(std::string_view name) {
    uint32_t h = 0;
    for (const char c : name) h = (31u * h + static_cast<uint8_t>(c)) % 15485863u;
    return h;
}

bool Read(const Key& key, size_t most, std::string& bytes) { return Game().Read(files::RelOf(key), most, bytes); }
bool Keep(const Key& key, std::string_view bytes) { return Game().Keep(files::RelOf(key), bytes); }
void Drop(const Key& key) { Game().Drop(files::RelOf(key)); }
bool ReadList(ListFile which, size_t most, std::string& bytes) { return Game().Read(files::RelOf(which), most, bytes); }
bool KeepList(ListFile which, std::string_view bytes) { return Game().Keep(files::RelOf(which), bytes); }
void DropList(ListFile which) { Game().Drop(files::RelOf(which)); }

std::wstring MakeWorkFolder() { return Game().MakeWorkFolder(); }

void RemoveWorkFolder(const std::wstring& folder) {
    if (!folder.empty()) files::DeleteWork(folder);
}

void AskTotals(std::function<void(Totals)> done) {
    try {
        std::thread([done] {
            Totals totals;
            try {
                totals = Game().Count();
            } catch (const std::exception& e) {
                UE_LOGE("catalog_cache: the count ended with %s", e.what());
            }
            ue_wrap::game_thread::Post([done, totals] { done(totals); });
        }).detach();
    } catch (const std::system_error& e) {
        UE_LOGE("catalog_cache: the count's thread did not start (%s)", e.what());
        done(Totals{});
    }
}

void Clear() {
    try {
        std::thread([] {
            try {
                Game().Clear();
            } catch (const std::exception& e) {
                UE_LOGE("catalog_cache: the clearing ended with %s", e.what());
            }
        }).detach();
    } catch (const std::system_error& e) {
        UE_LOGE("catalog_cache: the clearing's thread did not start (%s)", e.what());
    }
}

bool DeleteOwn(const std::wstring& downloadedDir) {
    const std::wstring root = RootOf(downloadedDir);
    return root.empty() || files::DeleteOwnAt(root);
}

}  // namespace coop::catalog_cache
