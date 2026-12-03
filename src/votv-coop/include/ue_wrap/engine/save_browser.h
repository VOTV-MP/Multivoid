#pragma once

#include "ue_wrap/world/game_rules.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ue_wrap::save_browser {

struct SaveInfo {
    std::wstring slot;
    std::wstring displayName;
    int          mode = -1;
    std::wstring modeLabel;
    int          day = 0;
    int          points = 0;
    float        health = 0.f;
    float        maxHealth = 0.f;
    std::wstring version;
    bool         versionConflict = false;
    int64_t      lastPlayedTicks = 0;
    int64_t      mtime = 0;

    bool         isBackup = false;
    std::wstring parentSlot;
    std::wstring backupLabel;
    std::vector<SaveInfo> backups;
};

bool EnumerateSaves(std::vector<SaveInfo>& out);
bool CreateNamedSave(const std::wstring& name, uint8_t mode, std::wstring& outSlot,
                     const std::vector<std::pair<std::string, std::string>>& rules = {});
bool CreateNamedSaveUnique(const std::wstring& baseName, uint8_t mode, std::wstring& outSlot,
                           const std::vector<std::pair<std::string, std::string>>& rules = {});
bool SlotExists(const std::wstring& slot);

// Apply rule overrides to an existing save slot on disk (Game thread).
bool ApplyRulesToSlot(const std::wstring& slot,
                      const std::vector<std::pair<std::string, std::string>>& rules);

// Read `localGameRules` of an existing save slot via LoadGameFromSlot (Game thread).
bool ReadSlotRules(const std::wstring& slot, std::vector<ue_wrap::game_rules::RuleField>& out);

// Read raw `preview` image bytes from `<SaveGames>/<slot>.sav` (Game thread after dir resolves).
bool ReadSlotPreview(const std::wstring& slot, std::vector<uint8_t>& outBytes);

void RefreshAsync();
uint64_t CopySaves(std::vector<SaveInfo>& out);
std::wstring GameVersion();
std::string Status();

}  // namespace ue_wrap::save_browser