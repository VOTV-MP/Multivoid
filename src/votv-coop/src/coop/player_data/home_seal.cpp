// coop/player_data/home_seal.cpp -- see coop/player_data/home_seal.h.

#include "coop/player_data/home_seal.h"

#include "coop/atomic_file/atomic_file.h"

#include <fstream>
#include <string_view>
#include <system_error>

namespace coop::home_seal {

Seal Read(const std::filesystem::path& serverDir, const std::string& mine) {
    const std::filesystem::path file = serverDir / kFile;
    std::error_code ec;
    if (std::filesystem::status(file, ec).type() == std::filesystem::file_type::not_found) return Seal::Missing;
    std::ifstream in(file, std::ios::binary);
    std::string line;
    if (mine.empty() || !in || !std::getline(in, line)) return Seal::Unknown;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    constexpr std::string_view kBound = "bound=";
    if (!line.starts_with(kBound)) return Seal::Unknown;
    const std::string_view value = std::string_view(line).substr(kBound.size());
    if (value == mine) return Seal::Own;
    // "none" is what a PC whose id cannot be read seals with: it names no PC to tell apart from this one.
    return value.empty() || value == "none" || mine == "none" ? Seal::Unknown : Seal::Foreign;
}

bool Write(const std::filesystem::path& serverDir, const std::string& mine) {
    if (mine.empty()) return false;
    return atomic_file::Write(serverDir / kFile, "bound=" + mine + "\n", atomic_file::Mode::Replace,
                              atomic_file::Sync::ToDisk)
        .ok();
}

bool Shuts(const Rule& rule, const std::filesystem::path& serverDir) {
    if (rule.oldCopy) return true;
    return rule.judged && Read(serverDir, rule.mine) != Seal::Own;
}

const char* Word(Seal seal) {
    switch (seal) {
    case Seal::Own:     return "own";
    case Seal::Foreign: return "foreign";
    case Seal::Unknown: return "unknown";
    case Seal::Missing: break;
    }
    return "missing";
}

}  // namespace coop::home_seal
