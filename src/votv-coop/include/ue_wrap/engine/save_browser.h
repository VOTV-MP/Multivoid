// ue_wrap/engine/save_browser.h -- VOTV save enumeration + creation. Engine-wrapper layer
// (principle 7): NO coop, network or gameplay state lives here. The UFunction-driven
// parts -- create, exists, and the scan's stage A -- are GAME THREAD ONLY.
//
// EnumerateSaves lists <SavedDir>/SaveGames/*.sav -- directory from the native
// GetProjectSavedDirectory, subsaves told apart through lib_C::processSaveNameIntoSubsave
// -- and reads each row's metadata DIRECTLY from the file's GVAS tag stream
// (ue_wrap/gvas_meta), taking saveSlot_C CDO defaults for delta-omitted properties.
// Driving loadSlots instead means N calls to LoadGameFromSlot, a full 15-20 MB
// deserialize per save on the game thread, which froze the picker for seconds once
// real saves accumulated. Non-saveSlot_C slots are excluded; b_* is the SANDBOX prefix and is
// never filtered. A backup (`<main>_SUB_<n>`) is listed under its main save in
// SaveInfo::backups; one whose main is gone is a standalone entry.
// CreateNamedSave mirrors VOTV's create primitive: CreateSaveGameObject(saveSlot_C)
// + SaveGameToSlot(obj, "<prefix><name>", 0), a persisted-at-creation blank save.

#pragma once

#include "ue_wrap/world/game_rules.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ue_wrap::save_browser {

// One existing save, with the metadata a picker row needs (read off UsaveSlot_C).
struct SaveInfo {
    std::wstring slot;         // slot name (== the <slot>.sav filename minus extension)
    std::wstring displayName;  // slot minus the mode prefix (for the list)
    int          mode = -1;    // enum_gamemode ordinal (story=0, ...); -1 = unknown
    std::wstring modeLabel;    // "Story" / "Sandbox" / "Infinite" / ... (display)
    int          day = 0;      // UsaveSlot_C::Day
    int          points = 0;   // UsaveSlot_C::Points
    float        health = 0.f; // UsaveSlot_C::health
    float        maxHealth = 0.f;  // UsaveSlot_C::maxHealth
    std::wstring version;      // UsaveSlot_C::Version
    bool         versionConflict = false;  // Version differs from the running game's (GameVersion):
                                           // the case the game's own slot menu warns about
    int64_t      lastPlayedTicks = 0;  // UsaveSlot_C::lastDate (FDateTime ticks, 100ns)
    int64_t      mtime = 0;            // the .sav file's last-write stamp: the scan's newest-first order

    bool         isBackup = false;     // a subsave (`<main>_SUB_<n>`), by the game's own classifier
    std::wstring parentSlot;           // a backup's main slot, as the classifier names it
    std::vector<SaveInfo> backups;     // a main save's backups, in the order of FolderRows
};

// A main save's folder as the game's slot menu lists it: the main row and its backups sorted together by saved date
// (ui_saveSlots::createSubsaves, the same sort call as the folders, newest on top: the folder's latestDate is its first
// row's), the rows with no saved date first (sortEmptySlots), ties by file mtime. The pointers point into `main`, which
// must outlive them. An orphan backup (isBackup, no main) is a folder of its one row. Pure; any thread.
std::vector<const SaveInfo*> FolderRows(const SaveInfo& main);

// Enumerate all existing saves, backups grouped under their main, with metadata (synchronous convenience
// path -- the picker uses RefreshAsync instead). `out` is replaced, sorted
// newest-first. Returns false if the save system can't be resolved yet (saveSlot_C
// not loaded / dir unresolved) -- `out` is then left empty. Game thread.
bool EnumerateSaves(std::vector<SaveInfo>& out);

// Create a brand-new, NAMED, mode-correct, PERSISTED save and return its full slot
// name ("<prefix><name>") in `outSlot`. `mode` is an enum_gamemode ordinal (story=0).
// Returns false on name collision (slot already exists) or if the save system isn't
// resolvable. Game thread only. The caller enters gameplay via the SAME path as any
// existing save: engine::LoadStorySave(outSlot). `rules` (game_rules keys and value texts, as
// game_rules::WriteSavedRule takes them) are written into the fresh save object before it is saved,
// the way the game's slot menu does for a new game; empty leaves the game's defaults. `mainMap` is the map a SANDBOX
// world opens on (saveSlot_C::mainMap, written as ui_saveSlots does for a new game, ui_saveSlots.cpp:395); empty leaves
// the class default, and a map named for a mode other than Sandbox is refused.
bool CreateNamedSave(const std::wstring& name, uint8_t mode, std::wstring& outSlot,
                     const std::vector<std::pair<std::string, std::string>>& rules = {},
                     const std::wstring& mainMap = {});

// The same creation, from a BASE name the caller does not need to have checked: probes
// "<base>", "<base> 2", "<base> 3" ... and creates the first one free.
//
// WHY IT EXISTS. `CreateNamedSave` refusing a taken name is correct -- a caller naming
// an exact slot deserves the truth rather than a silent rename. But the native hosting
// lane has no name field, so its base name is a CONSTANT, and a constant can be created
// exactly once: the second New Game a player ever hosted died on "already exists",
// aborted the boot and dropped them back on the server browser with no world made.
//
// Uniqueness is resolved HERE, against LIVE slots at the moment of creation, rather
// than by a picker filtering its save list: an enumeration a menu is holding can be
// minutes old, and a name that was free when it was CHOSEN is exactly the failure this
// closes. Game thread.
bool CreateNamedSaveUnique(const std::wstring& baseName, uint8_t mode, std::wstring& outSlot,
                           const std::vector<std::pair<std::string, std::string>>& rules = {},
                           const std::wstring& mainMap = {});

// Change the world rules of an EXISTING save the way the game's own rules editor does at menu time
// (ui_saveSlots.rulesSaved): LoadGameFromSlot, each rule into the loaded object's localGameRules,
// SaveGameToSlot. True when `rules` is empty or the file was rewritten; false when the slot could not
// be loaded or saved (nothing is then known to have changed). Run before the world loads from the
// slot. Game thread.
bool ApplyRulesToSlot(const std::wstring& slot,
                      const std::vector<std::pair<std::string, std::string>>& rules);

// A dev observer of the rules write (the hosting window's drill): `after` is told the slot and whether
// SaveGameToSlot took, on the game thread, right after the save was written by ApplyRulesToSlot or by
// CreateNamedSave with rules; `pointsDelta` is added to the save object's Points just before it is saved, a
// non-rule change the drill's red arm uses to prove its file check can fail. Null and 0 disarm. Game thread.
using RulesWrittenFn = void (*)(const std::wstring& slot, bool saved);
void SetRulesWriteProbe(RulesWrittenFn after, int pointsDelta);

// A save file keeps only the properties that differ from the class default (delta serialization), and the game's own
// load and save drops a tag whose value is the default. CompareToSlotDefault says whether the saveSlot_C class default
// object holds, for the top-level property `name`, the value whose file form is `payload` (gvas_meta::TopProperty's `type`
// and `bytes`): Int, Float, Bool, a plain one-byte Byte, Str and Name only; any other type, or a name the class does not
// have, is Unjudged. Game thread.
enum class DefaultCmp { Equal, Differs, Unjudged };
DefaultCmp CompareToSlotDefault(const std::wstring& name, const std::wstring& type, const std::vector<uint8_t>& payload);

// Delete a save slot's file (UGameplayStatics::DeleteGameInSlot, the engine's delete). True when the file was there and is
// gone. The game's slot menu does not use it: its delete MOVES the main save's file to "<SaveGames>_bin\"
// (uicomp_saveSlot::deleteSlot) and touches no backup, so a player's delete leaves the backups orphaned exactly as this one
// does. Said in the log. Game thread.
bool DeleteSlot(const std::wstring& slot);

// The rules a save holds (`localGameRules` of LoadGameFromSlot's object), for showing them before a
// host: one full deserialize of the slot, so ask on a player's action and keep the answer. `out` is
// cleared; false when the slot could not be loaded or holds no readable rules. Game thread.
bool ReadSlotRules(const std::wstring& slot, std::vector<ue_wrap::game_rules::RuleField>& out);

// <ProjectSavedDir>/SaveGames/ with its trailing slash, as the ENGINE names it (the native GetProjectSavedDirectory, which
// honours -saveddirsuffix). The engine is asked once, on the GAME thread, and the answer kept: any thread reads the kept
// answer, and a call from another thread before it exists returns empty. A failed ask is final, said once, and empty from
// then on. A file for slot `s` is this + s + ".sav". The mod primes it with a game-thread call at boot.
std::wstring SaveGamesDir();

// True iff a save slot already exists on disk (UGameplayStatics::DoesSaveGameExist).
// Game thread only. Used by the picker to validate a typed New-Game name live.
bool SlotExists(const std::wstring& slot);

// --- async cache for the render-thread picker (mirrors lobby_client) -------------

// Kick a scan: stage A (dir/classify/CDO defaults) on the game thread, stage B
// (per-file GVAS metadata reads, mtime-cached) on a worker thread; the result is
// cached for CopySaves. Non-blocking, safe from the render thread. Coalesces (no
// overlapping scans). Call on picker-open / explicit refresh / after
// CreateNamedSave -- not from the per-frame ImGui draw (the coalesce prevents
// OVERLAP, not a re-post-every-frame churn). True when THIS call started the scan, false when one was already
// in flight and this call did nothing.
bool RefreshAsync();

// Copy the cached save list (render thread). Returns a revision counter that bumps
// on each COMPLETED scan, so the UI can detect "new data landed".
uint64_t CopySaves(std::vector<SaveInfo>& out);

// The revision CopySaves would return, without the copy: a caller copies the list only when it differs from the one it
// holds. Any thread.
uint64_t Revision();

// Status() after a scan that could not start (the save system was not resolvable): the cache is then the one before.
inline constexpr const char* kStatusNotReady = "Save system not ready (try again)";

// The running game's version as its own slot menu compares it against a save's Version:
// lib_C::gameVersion with an empty prefix and suffix, which is the project version ("0.9.0").
// Resolved on the game thread by a scan; empty until one has. Any thread.
std::wstring GameVersion();

// One-line status for the picker footer ("Scanning..." / "N save(s)" / an error).
std::string Status();

}  // namespace ue_wrap::save_browser
