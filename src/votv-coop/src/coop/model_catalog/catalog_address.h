// coop/model_catalog/catalog_address.h -- where the catalog asks: the two hosts, the paths of the lists and of a model's
// files, and the developer's loopback address that stands in for both. Private to coop/model_catalog.

#pragma once

#include "coop/catalog_cache/catalog_types.h"

#include <string>
#include <string_view>

namespace coop::model_catalog::address {

struct Url {
    std::string hostPort;
    std::string path;
};

// Every byte outside A-Za-z0-9-_.~ percent-encoded.
std::string Encode(std::string_view bytes);
// `base` empty: the site's own hosts. `which` is one of the three lists; `kind` one of a model's four files.
Url ListUrl(std::string_view base, coop::catalog_cache::ListFile which);
Url FileUrl(std::string_view base, std::string_view name, coop::catalog_cache::Kind kind);
// Exactly `http://127.0.0.1:<port>` or `http://[::1]:<port>`.
bool IsLoopbackBase(std::string_view base);

// Game thread, before anything is asked: the dev row `catalog_base`, taken only for a loopback address in a rig's game.
void ReadBase();
const std::string& Base();   // empty: the site's own hosts. Any thread after ReadBase

}  // namespace coop::model_catalog::address
