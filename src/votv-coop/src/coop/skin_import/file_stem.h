// coop/skin_import/file_stem.h -- the name of a skin's file, made of its title. A title is a player's typing or a
// stranger's file name, so the stem holds letters and digits of any script, space, `-` and `_` alone: no path, no dot
// and no device name. Private to coop/skin_import.

#pragma once

#include <string>

namespace coop::skin_import {

// At most 60 UTF-16 units, no space at either end; `skin` when nothing is left, and for a title that is no UTF-8.
std::wstring FileStem(const std::string& title);

}  // namespace coop::skin_import
