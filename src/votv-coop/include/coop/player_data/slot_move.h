// coop/player_data/slot_move.h -- one unit of the player's data moved from the mod's folder to the
// player data folder, and the rule that says which of the two is used. A unit is one save slot's folder,
// or one file. Nothing that cannot be read is replaced, moved over or deleted: a step that fails leaves
// the old place as it is and in use.
//
// On one drive the unit is renamed. Onto another drive it is copied as bytes into `<unit>.moving-<pid>`
// beside the new place, the copy is compared with its source and renamed into place, and the source is
// renamed `<unit>.moved`; a later start removes that once the new files read. Where both places hold the
// data the new one wins, and the old one stays as `<unit>.kept-<UTC>`.

#pragma once

#include <filesystem>
#include <functional>

namespace coop::player_data {

using FileTest = bool (*)(const std::filesystem::path&);

// Yes: a file `isContent` accepts stands directly in the folder `unit`; with no test, `unit` is a file
// that is there. Unknown: it cannot be listed or asked about.
enum class Holds { No, Yes, Unknown };
Holds HoldsContent(const std::filesystem::path& unit, FileTest isContent);

// The folder in use for one slot: the new one if it holds content, else the old one if it does, else
// the new one. A folder that cannot be asked counts as holding some.
std::filesystem::path RootRule(const std::filesystem::path& oldSlot, const std::filesystem::path& newSlot,
                               FileTest isContent);

// One row of what is moved.
struct MoveItem {
    const wchar_t* name = L"";
    std::filesystem::path oldPlace;  // in the mod's folder
    std::filesystem::path newPlace;  // in the player data folder; empty: that folder cannot be used
    bool folderOfSlots = false;      // each folder in it is one unit, named by its save; else the place is one file
    FileTest isContent = nullptr;    // folder of slots: the files that make a slot count
    FileTest readsWhole = nullptr;   // a content file reads as what it is
};

// A selftest's and a dev row's hooks into a move.
struct MoveSeams {
    // In place of RenameThrough: 0, or the Win32 error.
    std::function<unsigned long(const std::filesystem::path&, const std::filesystem::path&)> rename;
    // Called after step 'a' (copied), 'b' (compared), 'c' (at the new place) and 'd' (the old one set
    // aside), with the path that step made.
    std::function<void(char, const std::filesystem::path&)> after;
};

// One write-through rename that replaces nothing and does not cross drives: 0, or the Win32 error.
unsigned long RenameThrough(const std::filesystem::path& from, const std::filesystem::path& to);

// Moves the unit at `oldUnit` to `newUnit`, if the old one holds content. The caller holds the unit's
// lock. `quiet` keeps a selftest's moves out of the log.
void MoveUnit(const MoveItem& item, const std::filesystem::path& oldUnit, const std::filesystem::path& newUnit,
              const MoveSeams& seams, bool quiet);

// Removes `<oldUnit>.moved` once every file in it stands in `newUnit` and every file there reads. The
// caller holds the unit's lock.
void DropMovedCopy(const MoveItem& item, const std::filesystem::path& oldUnit,
                   const std::filesystem::path& newUnit, bool quiet);

}  // namespace coop::player_data
