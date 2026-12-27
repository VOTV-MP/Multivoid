// coop/mod_data/place_rules.h -- what a folder for the player's files must be. Engine-free (Win32 and the
// mod's paths); any thread. A refusal is an enum: whoever shows it to the player words it.
//
// A folder the PLAYER names is asked everything (Check). A value read back from the record is asked its form
// only (CheckForm): whether the folder is there or takes a write is a question of the start that reads it.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::place_rules {

enum class Refusal : uint8_t {
    None,
    NotAPath,       // not `X:\...`, or with a character a file name cannot hold
    Network,        // a `\\` form; a mapped drive letter is allowed
    NoDrive,        // no drive of that letter
    InsideGame,     // the game's own folder, which an update or a reinstall rewrites
    InsideManager,  // a mod manager's profile, or the mod's package folder
    TooLong,        // over kLongestPath characters
    NotWritable,    // a test file could not be written
    SavesFolder,    // the game's saves folder itself; a folder inside it is allowed
    InsideFiles,    // inside the trees of the folder that holds the player's files now, or around it
};

// The longest folder that may be chosen: under it the longest personal path stays below 260.
inline constexpr size_t kLongestPath = 110;

// The folders a choice is measured against.
struct Surroundings {
    std::wstring game;     // the game's folder
    std::wstring profile;  // a mod manager's profile, "" when the game runs under none
    std::wstring package;  // the mod's package folder, "" when unknown
    std::wstring saves;    // the game's saves folder, "" when unknown
    size_t       longest = kLongestPath;
};
Surroundings Here();

struct Verdict {
    Refusal refusal = Refusal::None;
    bool    noAccessLists = false;  // a note, never a refusal: the drive cannot hide the key from other accounts
};

// A folder the player names. It may not exist yet: the write test then makes a folder in the nearest one
// that does, and removes it.
Verdict Check(const std::wstring& path, const Surroundings& at);

// NotAPath and Network only, touching no disk.
Refusal CheckForm(const std::wstring& path);

// `at` with every folder as Canonical gives it, for CheckText.
Surroundings Forms(const Surroundings& at);

// What a typed text says by itself: every refusal of Check but NotWritable, with names compared as typed, so a
// short name passes here and is caught by Check. Asks the drive's letter and nothing else of the disk.
Refusal CheckText(const std::wstring& path, const Surroundings& forms);

// A path as typed in the shape of a compare form: full, lower case, no trailing slash; no disk asked.
std::wstring LowerForm(const std::wstring& path);

// The one form of a path for compares: full, long names (as far as the path exists), lower case, no
// trailing slash. "" for a path with no full form. Only a path on a drive letter is asked of the disk, so a
// text from a file that names a server opens nothing.
std::wstring Canonical(const std::wstring& path);
uint64_t LongNameAsks();  // how often Canonical asked the disk; the selftest's

// A path as a log line writes it: bare when it lies in the game's, a mod manager's or the mod's own folder;
// any other is marked as text the player wrote, so a report replaces it. "(none)" for "".
std::string ForLog(const std::wstring& path);

// Whether `path` is `folder` or lies in it, both as Canonical gives them. False when either is "".
bool Within(const std::wstring& path, const std::wstring& folder);

}  // namespace coop::place_rules
