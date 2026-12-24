// coop/printer_model/model_names.h -- the names of a printer model that end up in file paths. The game pastes a section's
// name into the path of its texture, and a model's name names a folder, so each is one path component. Names are UTF-8 and
// their bounds are in bytes. Pure: no engine object, any thread.

#pragma once

#include "coop/printer_model/model_refusal.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::printer_model {

inline constexpr size_t kNameMaxBytes = 60;          // an o, g, usemtl or newmtl name
inline constexpr size_t kTextureNameMaxBytes = 200;  // the part of a texture's file name between its prefix and ".png"
inline constexpr size_t kModelNameMaxBytes = 95;     // a model's folder

// A character no name of a model, a folder or a section holds: a C0 control, a path separator, or one Windows reserves.
bool IsRefusedPathChar(uint32_t c);

// An o, g, usemtl or newmtl name: 1 to kNameMaxBytes of well-formed UTF-8, no refused path character, no "..", no control
// or bidirectional-control character, none of U+FF00..FFEF. An empty o, g or usemtl name is the caller's to keep.
Refusal CheckName(std::string_view utf8);

// The same rules for a texture's name, which may be empty and is up to kTextureNameMaxBytes.
Refusal CheckTextureName(std::string_view utf8);

// A model's own name, which names its folder on a guest: 1 to kModelNameMaxBytes, not ".", no refused path character, no
// "..", no trailing dot or space, no bidirectional control, none of U+FF00..FFEF, and no Windows device name (its stem
// before the first dot, trailing spaces cut).
Refusal CheckModelName(std::string_view utf8);

// A well-formed name case-folded code point by code point: what two names equal but for their case share.
std::u32string FoldName(std::string_view utf8);

}  // namespace coop::printer_model
