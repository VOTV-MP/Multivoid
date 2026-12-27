// coop/catalog_cache/catalog_cache.h -- the files this PC keeps of the model catalog, in <downloaded>\catalog\. A picture
// or a model is <hex of the site's name>-<hex of its date>.<s|l|m|t> in one of 32 folders 00..1f (SiteHash of the name
// % 32), so the site's own text never names a file. The lists and their state are list.* beside them, and a model job's
// scratch copy is in work-<pid>-<n>. Bound 256 MiB: models and large pictures go before small ones, in each the least
// recently used first; a file's write time is its last use, moved at most once a day. The folder is scanned once a
// process, never on the game thread, and every total comes from that index. Two games may share it: a missing file is not
// kept, a failed delete is left. A leaf: nothing of the network, the importer or the content store.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace coop::catalog_cache {

inline constexpr uint64_t kBound = 256ull << 20;

// The site's hash of a name: h = (31 h + byte) % 15485863, from 0. Its remainder by 32 is the name's folder, here and on
// the site.
uint32_t SiteHash(std::string_view name);

enum class Kind : uint8_t { Small, Large, Model, Textures };

// `name`: 1..32 bytes, the site's own. `date`: the list's, so that a newer model is another file.
struct Key {
    std::string name;
    uint64_t date = 0;
    Kind kind = Kind::Small;
};

enum class ListFile : uint8_t { Models, Tags, Versions, State };

// Blocking disk steps, not for the game thread. Each does nothing, and a read finds nothing, when there is no download
// folder or a link stands in the way. A file longer than `most` is deleted and not read.
bool Read(const Key& key, size_t most, std::string& bytes);
bool Keep(const Key& key, std::string_view bytes);
void Drop(const Key& key);
bool ReadList(ListFile which, size_t most, std::string& bytes);
bool KeepList(ListFile which, std::string_view bytes);
void DropList(ListFile which);

// A new empty folder work-<pid>-<n> in the cache, in the long form; empty when none can be made. Not for the game thread.
std::wstring MakeWorkFolder();
// model.mdl and modelT.mdl of such a folder, then the folder. Two files at most, so any thread.
void RemoveWorkFolder(const std::wstring& folder);

struct Totals {
    size_t files = 0;
    uint64_t bytes = 0;
};

// Game thread. `done` comes on the game thread with what is kept, after the scan.
void AskTotals(std::function<void(Totals)> done);
// Deletes every kept file on a thread of its own. Any thread.
void Clear();

// Deletes what the cache made under `downloadedDir` (its files, its temporaries and the work folders of processes that
// are gone) and nothing else; a link or a junction is refused. True when all of it went. Blocking.
bool DeleteOwn(const std::wstring& downloadedDir);

// The boot selftest, on folders of this process, once; a later call returns the first verdict and counts.
bool RunSelftest(int& passed, int& total);

}  // namespace coop::catalog_cache
