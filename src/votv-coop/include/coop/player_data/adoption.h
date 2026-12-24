// coop/player_data/adoption.h -- the settings, bans and rights of an install taken into the player data
// folder, once. A unit is copied there and the one in the mod's folder is left as it was, so that an update
// which empties the mod's folder, a rollback or a failed copy loses nothing; a unit that cannot be copied is
// used where it is. A mark beside the old files (adopted.txt) holds, for each unit and data folder, the
// digest of the old bytes that were met and a word for what became of them, which is never worked out again
// from the data folder's bytes, since those change by use. A mark that cannot be read has nothing compared or
// told: what the data folder holds is used, and what it lacks is copied. Engine-free: the caller names the two
// folders and the hash. coop/player_data/data_home.h keeps the process's answer.

#pragma once

#include "coop/player_data/home_seal.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace coop::data_home {

// The units, each a path under the folder it lives in. Every folder of kServersUnit is a unit of its own.
inline constexpr const wchar_t* kIniUnit = L"multivoid.ini";
inline constexpr const wchar_t* kContentServersUnit = L"content_servers.txt";
inline constexpr const wchar_t* kSeenPlayersUnit = L"multivoid-players.txt";
inline constexpr const wchar_t* kServersUnit = L"multivoid_servers";
inline std::wstring ServerUnit(std::wstring_view id) {
    std::wstring unit = kServersUnit;
    unit += L'\\';
    unit += id;
    return unit;
}

// SHA-256 as the net library offers it (coop/net/sha256.h), handed in so this stands below that module.
using HashFn = bool (*)(const void* data, size_t len, uint8_t out[32]);

struct Home {
    std::wstring folder;    // the unit stands at folder\unit; empty: there is nowhere
    bool oldCopy = false;   // the mod's folder, read because the data folder cannot be, after the unit was taken over
};

// What the player has to be told or asked.
struct Pending {
    bool unusable = false;  // the data folder cannot be made or read: everything is in the mod's folder
    bool readOnly = false;  // it can be read and not written
    std::vector<std::wstring> differ;         // the data folder's unit is in use, this install's differs: not told
    std::vector<std::wstring> copiedServers;  // server folders that stand in the data folder as copies: not named
    std::vector<std::wstring> gone;           // met before and then not in the data folder: the question is open
    std::vector<std::wstring> oldCopies;      // read from the mod's folder, where only an old copy is
    // Used from the mod's folder this start because the data folder could not take them: units, or
    // kServersUnit for every server folder.
    std::vector<std::wstring> fromMod;
};

// The answer for every unit.
struct Table {
    std::wstring mod;                   // the mod's folder, "" when there is none
    std::wstring data;                  // the data folder, "" when it cannot be made or read
    std::string binding;                // this PC's, which a server folder's seal is written and judged with
    bool oneFolder = false;             // the data folder is the mod's own: its seals are not judged
    // The digest of the old bytes of each unit in pending.gone, for the line its answer writes.
    std::map<std::wstring, std::string> goneDigest;
    Pending pending;
};

// A selftest's hook: called after step 'r' (what stood at the unit's place is renamed aside, before the old one
// is taken), 'a' (the copy stands under its temporary name), 'c' (at its place) and 'd' (its line written;
// "take them" writes it first), with the path that step made.
struct Seams {
    std::function<void(char, const std::filesystem::path&)> after;
};

// Takes every unit of `modDir` that `dataDir` has not met into it, and answers where each one lives.
// `dataDir` "" or one that cannot be read: nothing is taken. The two the same folder: nothing to take.
// A server folder's copy is sealed with `binding` (coop/player_data/home_seal.h); the seal is no part of a
// unit's digest, and the old folder's own is not carried over. `quiet` keeps a selftest's runs out of the log.
Table Adopt(const std::wstring& modDir, const std::wstring& dataDir, HashFn hash, const std::string& binding,
            const Seams& seams = {}, bool quiet = false);

// Where `unit` lives by `table`.
Home HomeIn(const Table& table, std::wstring_view unit);

// What the rights of the server folder `unit` are judged by: its seal counts where it stands in the data
// folder and that is not the mod's own; an old copy is shut.
home_seal::Rule SealRuleIn(const Table& table, std::wstring_view unit);

// The player closed the notice about `unit`: its line turns to done and it leaves the lists. False when
// nothing of it waited to be told or the line could not be written, so the notice comes again.
bool Told(Table& table, const std::wstring& unit);

// The player answered the question about what is gone, for every unit of pending.gone at once, each getting
// its line, made when there is none: `take` has the next start copy the old ones again, keeping what stands
// there by then under a .replaced- name; else they are never asked about again. False when nothing is pending
// or the lines could not be written: the units stay pending, so the question comes again.
bool Answer(Table& table, bool take);

// Boot selftest: the taking over on scratch folders of made-up files in the mod's data folder.
bool RunSelftest(HashFn hash);

}  // namespace coop::data_home
