// ui/skins_screen/skins_view.h -- what the skins screen lists, as a value: rows of up to five tiles, by group. Pure: it
// is made from what the caller has read (the registry's skins, the skin library's files, the worn name), so a boot
// selftest holds it.

#pragma once

#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_library.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ui::skins_view {

inline constexpr int kTilesPerRow = 5;

// A body of the game or a pak's skin, as the catalog lists it.
struct Listed {
    std::string name;
    std::string label;   // UTF-8, coop::skin_label::Of
    coop::skins::Group group = coop::skins::Group::Yours;   // coop::skins::GroupOf
};

// What a tile is: a skin, or the tile that stands last in the own group and opens the converter of models.
enum class Kind : uint8_t { Skin, Add };

struct Tile {
    Kind kind = Kind::Skin;   // an Add tile holds nothing else
    std::string name;    // the skin's name, its identity; empty for an own file that was refused without being read
    std::string label;   // UTF-8; an own file with no title to show goes by its file's name
    std::string file;    // an own file's name, UTF-8; empty for a skin of the game or of a pak
    coop::skin_file::library::State state = coop::skin_file::library::State::Ready;
    coop::skin_file::Refusal why = coop::skin_file::Refusal::None;   // Refused by the check: the first rule it broke
    coop::skin_file::library::Unread unread = coop::skin_file::library::Unread::No;   // Refused without it
    bool adult = false;
    bool worn = false;   // it is the pick and its file, if it has one, is Ready
};

struct Row {
    coop::skins::Group group = coop::skins::Group::Yours;
    bool head = false;         // the group's first row: the group's heading stands over it
    bool more = false;         // the own group's last row: the folder holds more files than are listed
    std::vector<Tile> tiles;   // 1 to kTilesPerRow
};

// The rows: the own group first and always (the pak skins as listed, the ready files by title, the other files in the
// library's order, then the Add tile), then the scientists, then the game's own, each only when it has a skin.
// `moreFiles` is library::More(). Names compare without case.
std::vector<Row> Make(const std::vector<Listed>& skins, const std::vector<coop::skin_file::library::Entry>& files,
                      const std::string& worn, bool moreFiles);

// The Add tile's key.
inline constexpr const char* kAddKey = "add:";

// What a tile is found by over a new view: the skin's name, "file:" and the file's name for a file that has none (one
// still being hashed, or refused before it was read), or kAddKey. Never empty.
std::string KeyOf(const Tile& tile);

// The row that holds the tile of `key`, and the tile: -1 and null when no tile has that key, and for an empty one. The
// tile lies in `rows`.
int RankOf(const std::vector<Row>& rows, const std::string& key);
const Tile* TileOf(const std::vector<Row>& rows, const std::string& key);

// The first tile that is a skin, null when none is.
const Tile* FirstSkin(const std::vector<Row>& rows);

// The boot selftest (once per process). Logs `skins_view selftest: N/N PASS` or the first failing case.
bool RunSelftest();

}  // namespace ui::skins_view
