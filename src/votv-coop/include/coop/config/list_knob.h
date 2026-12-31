// coop/config/list_knob.h -- a row whose value is a list of words parted by `+`, such as a [dev] red knob that takes
// several arms at once.

#pragma once

#include <string>

namespace coop::config {

// Whether `word` is one of `list`'s words.
inline bool ListHas(const std::string& list, const char* word) {
    return ("+" + list + "+").find("+" + std::string(word) + "+") != std::string::npos;
}

}  // namespace coop::config
