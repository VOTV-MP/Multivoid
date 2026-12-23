// coop/input/key_token.cpp -- see coop/input/key_token.h.

#include "coop/input/key_token.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace coop::input::key_token {

int KeyOfToken(const std::string& token, int whenEmpty) {
    if (token.empty()) return whenEmpty;
    if (token.size() == 1) return std::toupper(static_cast<unsigned char>(token[0]));
    return static_cast<int>(std::strtol(token.c_str(), nullptr, 0));
}

std::string TokenOfVk(int vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%02X", vk);
    return hex;
}

}  // namespace coop::input::key_token
