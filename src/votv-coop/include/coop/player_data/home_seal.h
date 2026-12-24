// coop/player_data/home_seal.h -- the seal of a server folder: the file `home` in it, one line `bound=<value>`,
// naming the PC the folder's rights were made on (coop/net/machine_id's binding, handed in). A folder that came
// from another PC carries that PC's seal or none, so its rights are not in force until the host says they are
// his. Engine-free and silent: a caller logs the word of a seal and never its value.

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::home_seal {

inline constexpr const wchar_t* kFile = L"home";

// What a server folder's seal says: this PC's; another PC's; none; or nothing that can be compared, being a
// file that cannot be read or holds no binding, or a PC whose id could not be read on either side. Every
// answer but the first shuts.
enum class Seal : uint8_t { Own, Foreign, Missing, Unknown };

// What one server folder's rights are judged by. coop/player_data/data_home.h says which applies.
struct Rule {
    bool judged = false;   // it stands in the data folder, which is not the mod's own folder: its seal counts
    bool oldCopy = false;  // an old copy, read because the data folder cannot be: shut whatever its seal says
    std::string mine;      // this PC's binding; "none" when its id cannot be read, and then only "none" is its own
};

Seal Read(const std::filesystem::path& serverDir, const std::string& mine);

// Seals `serverDir`, which exists, as this PC's. False when it cannot be written or `mine` is empty.
bool Write(const std::filesystem::path& serverDir, const std::string& mine);

// Whether the rights of `serverDir` are sealed out by `rule`, when its store holds anything.
bool Shuts(const Rule& rule, const std::filesystem::path& serverDir);

// "own", "foreign", "missing" or "unknown".
const char* Word(Seal seal);

}  // namespace coop::home_seal
