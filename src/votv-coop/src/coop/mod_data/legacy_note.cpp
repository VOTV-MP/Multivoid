// coop/mod_data/legacy_note.cpp -- see coop/mod_data/legacy_note.h.

#include "coop/mod_data/legacy_note.h"

#include "coop/mod_data/data_place.h"
#include "coop/mod_data/place_move.h"
#include "coop/mod_data/place_rules.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <system_error>

namespace coop::legacy_note {
namespace {

constexpr size_t kEntries = 8;         // LegacyFile's enumerators
constexpr size_t kNamesPerEntry = 2;   // the identity key and the per-account key; the rest hold one

// Per entry, the hashes of the names already noted (0 = a free slot). A slot is claimed with a
// compare-and-swap, so a name is noted once whichever threads call.
std::atomic<uint32_t> g_noted[kEntries][kNamesPerEntry];

uint32_t HashOf(const wchar_t* name) {
    uint32_t h = 2166136261u;
    for (; *name; ++name) h = (h ^ static_cast<uint32_t>(*name)) * 16777619u;
    return h == 0 ? 1u : h;
}

// True for the call that claims `h` in `file`'s row.
bool Claim(LegacyFile file, uint32_t h) {
    std::atomic<uint32_t>* row = g_noted[static_cast<size_t>(file)];
    for (size_t i = 0; i < kNamesPerEntry; ++i) {
        uint32_t cur = row[i].load(std::memory_order_acquire);
        if (cur == h) return false;
        if (cur == 0 && row[i].compare_exchange_strong(cur, h, std::memory_order_acq_rel)) return true;
        if (cur == h) return false;  // another thread claimed this very name first
    }
    return false;
}

// True once `h` was claimed in `file`'s row: read only, so a name already noted costs two loads.
bool Noted(LegacyFile file, uint32_t h) {
    const std::atomic<uint32_t>* row = g_noted[static_cast<size_t>(file)];
    for (size_t i = 0; i < kNamesPerEntry; ++i)
        if (row[i].load(std::memory_order_acquire) == h) return true;
    return false;
}

}  // namespace

void Once(LegacyFile file, const wchar_t* name) {
    if (!name || !*name || static_cast<size_t>(file) >= kEntries) return;
    const uint32_t h = HashOf(name);
    // Absence is not latched (the file can appear later): only a name already noted skips the stat.
    if (Noted(file, h)) return;
    std::wstring path;
    if (!ue_wrap::paths::ExistsBesideExe(name, &path)) return;
    if (!Claim(file, h)) return;
    if (file == LegacyFile::IdentityKey) {
        UE_LOGW("identity: legacy identity beside the exe (%ls) -- ignoring; a new identity is in "
                "the mod's folder", path.c_str());
        return;
    }
    const bool remade = file == LegacyFile::IniExample || file == LegacyFile::Thanks;
    const std::wstring data = remade ? ue_wrap::paths::ModDataDir() : coop::data_place::PersonalDir();
    if (data.empty()) {
        UE_LOGI("legacy %ls beside the exe -- ignoring; the mod has no data folder to hold it", name);
        return;
    }
    UE_LOGI("legacy %ls beside the exe -- ignoring; this data now lives in %s", name,
            coop::place_rules::ForLog(data).c_str());
}

void NoteSavesFolder(const std::wstring& savesDir) {
    if (savesDir.empty()) return;
    const std::wstring left = savesDir + L"multivoid";
    std::error_code ec;
    if (!std::filesystem::is_directory(left, ec)) return;
    // A folder the player chose is read, or will be: there is nothing to tell him.
    const coop::data_place::State& place = coop::data_place::Now();
    for (const std::wstring* chosen : {&place.personal, &place.downloaded, &place.folder})
        if (coop::place_move::SameFolder(left, *chosen)) return;
    const std::wstring& data = place.personal;
    UE_LOGW("data: the folder %ls is not read; copy what you want into %s", left.c_str(),
            data.empty() ? "the mod's folder" : coop::place_rules::ForLog(data).c_str());
}

void WarnIfNoDataFolder() {
    static std::atomic<bool> warned{false};
    if (!coop::data_place::PersonalDir().empty() || warned.exchange(true)) return;
    const coop::data_place::Trouble trouble = coop::data_place::Now().trouble;
    if (trouble == coop::data_place::Trouble::None) {
        UE_LOGW("data: the mod's data folder is missing (the identity line names the folder) -- every "
                "setting at its default, nothing saved this session");
    } else {
        UE_LOGW("data: your files' folder is not in use (%s) -- every setting at its default, nothing saved "
                "this session", coop::data_place::Named(trouble));
    }
}

}  // namespace coop::legacy_note
