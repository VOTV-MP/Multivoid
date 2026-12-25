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

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::save_guard {

// Snapshot the SaveGames directory (the one the engine names, ue_wrap/engine/save_browser's SaveGamesDir) into a timestamped
// SaveGames\coop_backup\<YYYYMMDD_HHMMSS>\ directory, pruning to the newest three. The directory is named <stamp>_partial
// until every entry is in it, and keeps that name when one could not be copied or the process died in the copy; partial
// backups are pruned apart, the newest three of them too, so they never push a complete one out. A second player's
// (coop/player_data OwnOnly) go to coop_backup in its own folder and are pruned there; with no such folder it has none.
// Idempotent per process (first call wins). Synchronous filesystem work; call it
// off the game thread (the harness bringup thread) BEFORE the coop session starts
// injecting state, so the snapshot reflects the pre-coop save. No-op (logged) if
// the save dir is absent (e.g. a brand-new game).
void BackupSaveOnSessionStart();

// The copy itself, from `saves` into the existing folder `into`: every top-level entry but the
// backups and the mod's data folder (`data`, coop/player_data, and whatever stands under the name
// `multivoid`), of which only the players' saved inventories are taken, from `data` ("" when there is
// none) into `into`\multivoid. No file whose name begins `multivoid_identity` is copied, at any depth and from any
// folder, so no form of a player key gets into a backup. Best effort per file; `files` and `bytes`
// count the top-level files copied. False when a file but the key's is missing from the copy;
// each one is said in the log, unless `quiet`.
bool CopySaves(const std::filesystem::path& saves, const std::filesystem::path& data,
               const std::filesystem::path& into, size_t& files, uintmax_t& bytes, bool quiet = false);

// Which of the backup directories `names` go.
std::vector<std::wstring> ToPrune(std::vector<std::wstring> names);

// Selftest: the prune on fixed names, and CopySaves on a scratch tree of made-up files in the mod's data folder.
bool RunSelftest();

}  // namespace coop::save_guard
