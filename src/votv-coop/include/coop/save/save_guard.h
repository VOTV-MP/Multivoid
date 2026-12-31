// coop/save/save_guard.h -- pre-session backup of the VOTV save directory.
//
// VOTV writes saves NON-ATOMICALLY: stock GameplayStatics::SaveGameToSlot truncates and
// overwrites the .sav in place -- four in-place writes per save through
// saveSlot_C::saveToSlot, with no temp-and-rename -- so a crash or a bad coop-era write
// leaves a corrupt save and the engine has no recovery of its own. A pre-session snapshot is
// therefore the ONLY recovery path.
//
// Persistence is host-only: the HOST's save is the canonical one being written during coop
// and clients are blocked from saving, their own save left untouched, so only the host needs
// the backup. The caller gates on role.
#pragma once

#include "coop/player/player_profile_store.h"  // SetFiles, the stored inventories a backup takes

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::save_guard {

// Snapshot the SaveGames directory (the one the engine names, ue_wrap/engine/save_browser's SaveGamesDir) into a timestamped
// SaveGames\coop_backup\<YYYYMMDD_HHMMSS>\ directory, with the stored inventories of the save `slot` and its main save
// under multivoid-inventories\<save>\ ("" for a world with no file: none), then prune (ToPrune). The directory is named
// <stamp>_partial until every entry is in it, and keeps that name when one could not be copied or the process died in
// the copy. Nothing is made when the newest complete backup already holds every file as it stands.
// Idempotent per process (first call wins). Synchronous filesystem work; call it
// off the game thread (the harness bringup thread) BEFORE the coop session starts
// injecting state, so the snapshot reflects the pre-coop save. No-op (logged) if
// the save dir is absent (e.g. a brand-new game).
void BackupSaveOnSessionStart(const std::wstring& slot);

// What one backup came to.
enum class Made : uint8_t { Whole, Partial, Unchanged, Failed };

// One backup of `saves` and of the stored inventories `sets` under `root`, named `stamp`, then the prune of `root`.
// `setsListed` false says a folder of `sets` could not be read to its end, so the backup is not whole.
Made BackUp(const std::filesystem::path& saves, const std::vector<coop::player_profile_store::SetFiles>& sets,
            bool setsListed, const std::filesystem::path& root, const std::wstring& stamp, bool quiet = false);

// The copy itself, from `saves` into the existing folder `into`: every top-level entry but the
// backups and a folder named `multivoid` (build 397 left the password and the bans in one). At any
// depth, no file whose name begins `multivoid_identity` or `multivoid-places` is copied, nor a folder
// that holds the mark of a player's folder, so no player key, chosen folder or record of one gets into a
// backup. Best effort per file; `files` and `bytes` count the top-level files copied. False when a file
// that belongs in the copy is missing from it; each one is said in the log, unless `quiet`.
bool CopySaves(const std::filesystem::path& saves, const std::filesystem::path& into, size_t& files,
               uintmax_t& bytes, bool quiet = false);

// A backup directory and the bytes it holds.
struct Backup {
    std::wstring name;
    uint64_t bytes = 0;
};

// Which of the backup directories go. Only a name of ours, <YYYYMMDD_HHMMSS> or that with _partial, is counted or given
// back. Kept: the newest three complete ones; the newest of each of the last seven days that have any, the oldest of
// those going first while all the kept complete ones exceed 2 GiB; and the newest three partial ones. `made`, the backup
// just written, is never given back, whatever later dates a clock once ahead left.
std::vector<std::wstring> ToPrune(std::vector<Backup> backups, const std::wstring& made = {});

// Selftest: the prune on fixed names, and the copy and BackUp on scratch trees of made-up files in the mod's data folder.
bool RunSelftest();

}  // namespace coop::save_guard
