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


namespace coop::save_guard {

// Snapshot the SaveGames directory (the one the engine names, ue_wrap/engine/save_browser's SaveGamesDir) into a timestamped
// SaveGames\coop_backup\<YYYYMMDD_HHMMSS>\ directory, pruning to the newest three. The directory is named <stamp>_partial
// until every entry is in it, and keeps that name when one could not be copied or the process died in the copy; partial
// backups are pruned apart, the newest three of them too, so they never push a complete one out.
// Idempotent per process (first call wins). Synchronous filesystem work; call it
// off the game thread (the harness bringup thread) BEFORE the coop session starts
// injecting state, so the snapshot reflects the pre-coop save. No-op (logged) if
// the save dir is absent (e.g. a brand-new game).
void BackupSaveOnSessionStart();

// Which backups the prune takes, checked on fixed names. No file is touched.
bool RunSelftest();

}  // namespace coop::save_guard
