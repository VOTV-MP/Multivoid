// coop/moderation/record_file.cpp -- see coop/moderation/record_file.h.

#include "coop/moderation/record_file.h"

#include <nlohmann/json.hpp>

#include <fstream>
#include <iterator>
#include <system_error>

namespace fs = std::filesystem;

namespace coop::record_file {

WholeFile ReadWhole(const fs::path& path) {
    WholeFile out;
    std::error_code ec;
    const bool exists = fs::exists(path, ec);
    if (ec) {
        out.state = FileState::Unreadable;
        return out;
    }
    if (!exists) return out;
    std::ifstream f(path, std::ios::binary);
    if (f) {
        out.text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        if (!f.bad()) {
            out.state = FileState::Text;
            return out;
        }
        out.text.clear();
    }
    out.state = FileState::Unreadable;
    return out;
}

bool IsHex32(std::string_view s) {
    if (s.size() != 32) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    return true;
}

bool IsLowerHex32(std::string_view s) {
    if (!IsHex32(s)) return false;
    for (char c : s)
        if (c >= 'A' && c <= 'F') return false;
    return true;
}

void ReadMaker(const nlohmann::json& rec, char (&by)[33]) {
    by[0] = '\0';
    const auto it = rec.find("by");
    if (it == rec.end() || !it->is_string()) return;
    std::string id = it->get<std::string>();
    if (!IsHex32(id)) return;
    for (char& c : id)
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    SetField(by, id);
}

bool ReadString(const nlohmann::json& rec, const char* key, std::string* out) {
    const auto it = rec.find(key);
    if (it == rec.end()) return true;
    if (!it->is_string()) return false;
    *out = it->get<std::string>();
    return true;
}

}  // namespace coop::record_file
