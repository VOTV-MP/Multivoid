#pragma once

#include <cstdint>
#include <string>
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
bool CreateNamedSave(const std::wstring& name, uint8_t mode, std::wstring& outSlot);
bool CreateNamedSaveUnique(const std::wstring& baseName, uint8_t mode, std::wstring& outSlot);
bool SlotExists(const std::wstring& slot);

void RefreshAsync();
uint64_t CopySaves(std::vector<SaveInfo>& out);
std::wstring GameVersion();
std::string Status();

}  // namespace ue_wrap::save_browser