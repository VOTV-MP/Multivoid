// coop/catalog_cache/catalog_types.h -- the values the cache's parts and its callers pass, and the site's hash of a name.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::catalog_cache {

// The site's hash of a name: h = (31 h + byte) % 15485863, from 0. Its remainder by 32 is the name's folder, here and on
// the site.
inline uint32_t SiteHash(std::string_view name) {
    uint32_t h = 0;
    for (const char c : name) h = (31u * h + static_cast<uint8_t>(c)) % 15485863u;
    return h;
}

enum class Kind : uint8_t { Small, Large, Model, Textures };

// `name`: 1..32 bytes, the site's own. `date`: the list's, so that a newer model is another file.
struct Key {
    std::string name;
    uint64_t date = 0;
    Kind kind = Kind::Small;
};

enum class ListFile : uint8_t { Models, Tags, Versions, State };

struct Totals {
    size_t files = 0;
    uint64_t bytes = 0;
};

}  // namespace coop::catalog_cache
