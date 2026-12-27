// coop/model_catalog/catalog_list.h -- the site's three lists made into the List, and the rule that the three are one
// set. Pure: bytes in, a List out, on any thread. Private to coop/model_catalog.

#pragma once

#include "catalog_fetch.h"
#include "coop/model_catalog/model_catalog.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace coop::model_catalog::lists {

inline constexpr size_t kSets = 3;   // models, tags, versions: the order of catalog_cache::ListFile
inline constexpr std::array<size_t, kSets> kBytesMax = {8u << 20, 1u << 20, 256u << 10};
inline constexpr size_t kEntriesMax = 40000;
inline constexpr size_t kNameMax = 32;
inline constexpr uint32_t kModelSizeMax = 32u << 20;

using Bodies = std::array<std::string, kSets>;

struct Parsed {
    std::shared_ptr<List> list;   // null: the set is refused, `why` says by which rule
    uint32_t leftOut = 0;         // entries that break a rule
    const char* why = "";
};

// 1..32 bytes of printable ASCII, none of / \ % ? # ", and neither "." nor "..".
bool NameOk(std::string_view name);

Parsed Parse(const Bodies& bodies, size_t entriesMax = kEntriesMax);

// The three answers of one asking: taken only together, each a 200, or a 304 over its list of `kept`, which is null
// when no whole set is kept. `taken` then holds the three bodies.
bool Take(const std::array<fetch::Reply, kSets>& replies, const Bodies* kept, Bodies& taken, Parsed& out);

}  // namespace coop::model_catalog::lists
