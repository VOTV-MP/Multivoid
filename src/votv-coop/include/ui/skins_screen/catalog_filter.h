// ui/skins_screen/catalog_filter.h -- which entries of the model catalog the Skins screen's catalog tab lists: those
// whose name holds every word of the search, ASCII case ignored, and none marked adult unless they are asked for. Pure;
// no widget, no network. See coop/model_catalog/model_catalog.h for the list.

#pragma once

#include "coop/model_catalog/model_catalog.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ui::catalog_filter {

// The places in `list` of the entries shown, in the list's order. `search` is UTF-8, its words parted by spaces; an empty
// search holds for every name.
std::vector<uint32_t> Indices(const coop::model_catalog::List& list, const std::string& search, bool showAdult);

// The boot selftest, once per process: the rules above, and a search over 16000 names timed into the log. Logs
// `catalog_filter selftest: N/N PASS` or the first failing case.
bool RunSelftest();

}  // namespace ui::catalog_filter
