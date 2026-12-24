// coop/printer_model/model_cfg.h -- the mtl and the properties.cfg of a printer model: their readers and canonical writers.
//
// The mtl keeps newmtl and Kd. The cfg is a table: the keys the game writes, and filter_<type>_<name> per texture, each at
// most once (the last line wins), every number finite and clamped; any other line is gone. The text a reader writes reads
// back as itself. Bounded in bytes before it allocates, linear in the input, never throws. Pure: any thread.

#pragma once

#include "coop/printer_model/model_refusal.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::printer_model {

inline constexpr size_t   kMtlMaxBytes = 64u << 10;
inline constexpr size_t   kCfgMaxBytes = 64u << 10;
inline constexpr uint32_t kMtlMaxMaterials = 32;
inline constexpr uint32_t kCfgMaxFilters = 160;

// `text` is the canonical mtl, empty unless the answer is None.
Refusal ReadMtl(std::string_view raw, std::string& text);

// `raw` is UTF-8, or UTF-16 little-endian behind its byte order mark. `text` is the canonical cfg in UTF-8, empty unless
// the answer is None.
Refusal ReadCfg(std::string_view raw, std::string& text);

}  // namespace coop::printer_model
