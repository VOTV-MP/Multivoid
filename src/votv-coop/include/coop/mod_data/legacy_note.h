// coop/mod_data/legacy_note.h -- the mod's own data folder, as seen from the places an older build kept
// files in: the notice for a file beside the executable, the one for a folder in the game's SaveGames,
// and the one warning for a session with no data folder.
//
// A player's files (the ini, the server folders, the player profiles, the seen list, the identity
// key) lie in coop::data_place::PersonalDir(), what the mod makes again (the ini example, the thanks
// cache) in ue_wrap::paths::ModDataDir(). A file of the same name beside
// the exe, and a `multivoid` folder in SaveGames, are read by nothing and are the player's: this module
// reads, moves and deletes none of them, and says once that each is ignored and where the data lives
// instead. It goes, with its callers and ue_wrap::paths::ExistsBesideExe, two releases after the move
// ships.

#pragma once

#include <cstdint>
#include <string>

namespace coop::legacy_note {

// The files an older build kept beside the exe. One owner calls Once for each, at the one site that
// reads its data.
enum class LegacyFile : uint8_t {
    Ini,
    IniExample,
    Servers,
    CoopPlayers,
    SeenPlayers,
    Thanks,
    BanList,
    IdentityKey,
};

// When `name` exists beside the exe (and the exe folder is not itself the data folder), logs once
// per (file, name): INFO "legacy <name> beside the exe -- ignoring; this data now lives in
// <the data folder>" (with no data folder: "... ignoring; the mod has no data folder to hold
// it"), and for IdentityKey, whose loss is a reset identity, a WARN naming the file's full path.
// A name already noted costs no stat; one that is absent is asked again. An entry holds at most
// two names (the identity key and the per-account key). Any thread.
void Once(LegacyFile file, const wchar_t* name);

// Logs, WARN, when a `multivoid` folder stands in the game's SaveGames: it is not read, and the player
// copies what he wants into the data folder. Silent when it is a folder he chose. `savesDir` ends with a
// separator; empty logs nothing.
// Called once per start. Any thread.
void NoteSavesFolder(const std::wstring& savesDir);

// Logs once, WARN, when coop::data_place::PersonalDir() is empty: the session runs on defaults and
// saves nothing of the mod's. Silent otherwise. Any thread.
void WarnIfNoDataFolder();

}  // namespace coop::legacy_note
