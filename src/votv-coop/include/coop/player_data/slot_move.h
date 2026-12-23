// coop/player_data/slot_move.h -- one unit of the player's data moved from the mod's folder to the
// player data folder, and the rule that says which of the two is used. A unit is one save slot's folder,
// or one file. Nothing that cannot be read is replaced, moved over or deleted: a step that fails leaves
// the old place as it is and in use.
//
// On one drive the unit is renamed. Onto another drive it is copied as bytes into `<unit>.moving-<pid>`
// beside the new place, the copy is compared with its source and renamed into place, and the source is
// renamed `<unit>.moved`; a later start removes that once the new files read. Where both places hold the
// data the new one wins, and the old one is set aside as `<unit>.kept-<UTC>` beside it (PutAside).

#pragma once

#include <filesystem>
#include <functional>

namespace coop::player_data {

using FileTest = bool (*)(const std::filesystem::path&);

// Yes: a file `isContent` accepts stands directly in the folder `unit`; with no test, `unit` is a file
// that is there. Unknown: it cannot be listed or asked about.
enum class Holds { No, Yes, Unknown };
Holds HoldsContent(const std::filesystem::path& unit, FileTest isContent);

// The folder in use for one slot: the new one if it holds content or is marked, else the old one if it
// holds content, else the new one. A folder that cannot be asked counts as holding some.
std::filesystem::path RootRule(const std::filesystem::path& oldSlot, const std::filesystem::path& newSlot,
                               FileTest isContent);

// A slot's folder in the player data folder that holds this file counts as holding a set though none is in
// it: what stands under its name in the mod's folder is another world's, never read back and never moved
// in. For where that could not be set aside.
inline constexpr const wchar_t* kSettledMark = L".settled";
bool MarkSettled(const std::filesystem::path& newSlot);

// One row of what is moved.
struct MoveItem {
    const wchar_t* name = L"";
    std::filesystem::path oldPlace;  // in the mod's folder
    std::filesystem::path newPlace;  // in the player data folder; empty: that folder cannot be used
    bool folderOfSlots = false;      // each folder in it is one unit, named by its save; else the place is one file
    FileTest isContent = nullptr;    // folder of slots: the files that make a slot count
    FileTest readsWhole = nullptr;   // a content file reads as what it is
    // Folder of slots: the files a slot is moved for, the content ones and those that go with them without
    // making it count (a folder of these alone moves, and is never a set in use). Null: the content files.
    FileTest travels = nullptr;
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

// Moves the unit at `oldUnit` to `newUnit`, if the old one holds a file that travels. The caller holds the
// unit's lock. `quiet` keeps a selftest's moves out of the log.
void MoveUnit(const MoveItem& item, const std::filesystem::path& oldUnit, const std::filesystem::path& newUnit,
              const MoveSeams& seams, bool quiet);

// Takes `unit` out from under its name and deletes nothing: to `<newUnit>.kept-<UTC>` in the player data
// folder, by the same move (one rename, or across drives copy, compare, rename, the source then renamed
// `<unit>.moved`); in place, as `<unit>.kept-<UTC>`, when `newUnit` is empty or that failed. Returns where
// it lies, empty when it stays under its name. The name is free: a counter follows the time while taken.
std::filesystem::path PutAside(const MoveItem& item, const std::filesystem::path& unit,
                               const std::filesystem::path& newUnit, const MoveSeams& seams, bool quiet);

// Removes `<oldUnit>.moved` once every file in it stands in `newUnit` and every file there reads. The
// caller holds the unit's lock.
void DropMovedCopy(const MoveItem& item, const std::filesystem::path& oldUnit,
                   const std::filesystem::path& newUnit, bool quiet);

}  // namespace coop::player_data
