// coop/player/player_profile_selftest.h -- what the profile store's boot selftests share: a case's own folder of made-up
// sets and save files, a file held as another program holds it, and the count. The made-up files stand in the mod's data
// folder; no real set is read.
//
// Co-located with the two selftest units: player_profile_store_selftest.cpp and player_profile_world_selftest.cpp.

#pragma once

#include "coop/atomic_file/scratch_tree.h"
#include "player_profile_record.h"  // co-located: what a folder says about itself
#include "player_profile_sets.h"    // co-located: the folders a case names
#include "ue_wrap/core/log.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace coop::player_profile_store::selftest {

using Files = std::vector<std::string>;

// A profile's name is 32 hex digits; a case's bytes may be any text, which is copied as it is.
inline constexpr const wchar_t* kGuidFile = L"0123456789abcdef0123456789abcdef.json";
inline const std::string kName = "0123456789abcdef0123456789abcdef.json";

struct Case {
    sets::Slots at;
    std::filesystem::path Slot(const wchar_t* slot) const { return at.folder / slot; }
    void PutSet(const wchar_t* slot, const char* text) const {
        coop::atomic_file::scratch::Put(Slot(slot) / kGuidFile, text);
    }
    void PutRecord(const wchar_t* slot, const char* text) const {
        coop::atomic_file::scratch::Put(Slot(slot) / record::kFileName, text);
    }
    // A save file of the slot, written `hoursAgo`.
    void Save(const wchar_t* slot, int hoursAgo) const {
        const std::filesystem::path file = at.saves / (std::wstring(slot) + L".sav");
        coop::atomic_file::scratch::Put(file, "w");
        std::error_code ec;
        std::filesystem::last_write_time(
            file, std::filesystem::file_time_type::clock::now() - std::chrono::hours(hoursAgo), ec);
    }
    record::Folder Look(const wchar_t* slot) const { return record::Look(Slot(slot), /*quiet=*/true); }
    record::Kind KindOf(const wchar_t* slot) const { return Look(slot).kind; }
    // Every file of the sets but the records, whose ids are new each time.
    Files All() const {
        Files out;
        for (std::string& line : coop::atomic_file::scratch::Tree(at.folder))
            if (line.find("/set.txt=") == std::string::npos) out.push_back(std::move(line));
        return out;
    }
};

inline Case Make(const std::filesystem::path& root, const wchar_t* name) {
    Case c;
    c.at.folder = root / name;
    c.at.saves = root / (std::wstring(name) + L"-saves");
    c.at.quiet = true;
    return c;
}

// A file or folder held by another program; a folder held so cannot be listed.
inline HANDLE Hold(const std::filesystem::path& path, DWORD share) {
    return ::CreateFileW(path.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
}

inline void Verdict(bool ok, const char* what, int& passed, int& total) {
    ++total;
    if (ok) ++passed;
    else UE_LOGE("player_profile selftest FAIL: %s", what);
}

// The store's own rules on a world named by the case (player_profile_world.h). Defined in
// player_profile_world_selftest.cpp.
void Worlds(const std::filesystem::path& root, int& passed, int& total);

}  // namespace coop::player_profile_store::selftest
