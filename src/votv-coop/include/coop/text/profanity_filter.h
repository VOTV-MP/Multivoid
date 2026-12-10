#pragma once

#include <string>
#include <string_view>

namespace coop::text {

enum class CensorMode : unsigned char {
    Off  = 0,
    Mask = 1,
};

CensorMode ParseCensorMode(std::string_view token);

std::string CensorText(std::string_view utf8, CensorMode mode);

}  // namespace coop::text