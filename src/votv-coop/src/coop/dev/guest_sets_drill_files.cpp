// coop/dev/guest_sets_drill_files.cpp -- see guest_sets_drill_detail.h.

#include "guest_sets_drill_detail.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/items/inventory_wire.h"
#include "coop/player/player_profile_store.h"  // ProfileDirOf, the folder of a slot's profiles
#include "../player/player_profile_files.h"    // co-located with the store: a profile file's text and its read
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cwchar>
#include <system_error>
#include <vector>

namespace coop::dev::guest_sets_drill::detail {
namespace {

namespace fs    = std::filesystem;
namespace files = coop::player_profile_store::files;

// The made-up guest the drill owns: every profile file it removes is named by this id.
constexpr const wchar_t* kGuest = L"5e75d4115e75d4115e75d4115e75d411";

std::wstring GuestFile() { return std::wstring(kGuest) + L".json"; }

bool IsKeptFolder(const fs::path& dir) { return dir.filename().wstring().find(L".kept-") != std::wstring::npos; }

// The folders under coop_players of the main slot's world: its own, its backups' and what was set aside from either.
std::vector<fs::path> FamilyDirs(const std::wstring& main) {
    std::vector<fs::path> out;
    if (main.empty()) return out;
    const fs::path root = SlotDir(main).parent_path();
    if (root.empty()) return out;
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code entryEc;
        if (!it->is_directory(entryEc)) continue;
        const std::wstring name = it->path().filename().wstring();
        if (::_wcsicmp(name.c_str(), main.c_str()) == 0 || StartsWith(name, main + L"_SUB_") ||
            StartsWith(name, main + L".kept-"))
            out.push_back(it->path());
    }
    return out;
}

// Removes the guest's files from `dir`. A folder set aside is touched only when it holds nothing else, and then goes.
void RemoveOurs(const fs::path& dir) {
    const bool kept = IsKeptFolder(dir);
    std::vector<fs::path> ours;
    bool other = false;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (StartsWith(it->path().filename().wstring(), std::wstring(kGuest) + L".")) ours.push_back(it->path());
        else other = true;
    }
    if (ec || ours.empty() || (kept && other)) return;
    for (const fs::path& file : ours)
        if (!fs::remove(file, ec) && ec)
            UE_LOGW("guest-sets: '%s' could not be removed (%s)", ue_wrap::log::Text(file.wstring()).c_str(),
                    ec.message().c_str());
    if (kept) fs::remove(dir, ec);
}

void LogFolder(const fs::path& dir) {
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) {
        UE_LOGW("guest-sets: folder '%s': absent", ue_wrap::log::Text(dir.wstring()).c_str());
        return;
    }
    UE_LOGW("guest-sets: folder '%s':", ue_wrap::log::Text(dir.wstring()).c_str());
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code sizeEc;
        const auto size = fs::file_size(it->path(), sizeEc);
        UE_LOGW("guest-sets:   '%s' %llu bytes", ue_wrap::log::Text(it->path().filename().wstring()).c_str(),
                static_cast<unsigned long long>(sizeEc ? 0 : size));
    }
}

}  // namespace

bool StartsWith(const std::wstring& name, const std::wstring& head) {
    return name.size() >= head.size() && ::_wcsnicmp(name.c_str(), head.c_str(), head.size()) == 0;
}

fs::path SlotDir(const std::wstring& slot) { return fs::path(coop::player_profile_store::ProfileDirOf(slot)); }

std::string ProfileText(bool later) {
    coop::player_profile::Profile profile;
    if (later) profile.pose = {100.f, 200.f, 300.f, 90.f, true};
    return files::FileText(coop::inventory_wire::Serialize(profile), later ? "guest-sets later" : "guest-sets");
}

bool Plant(const std::wstring& slot, const std::string& text, bool* madeDir) {
    const fs::path dir = SlotDir(slot);
    if (dir.empty()) return false;
    std::error_code ec;
    const bool made = fs::create_directories(dir, ec);
    if (ec) return false;
    if (made && madeDir) *madeDir = true;
    return coop::atomic_file::Write(dir / GuestFile(), text, coop::atomic_file::Mode::Replace,
                                    coop::atomic_file::Sync::ToDisk).ok();
}

bool Holds(const fs::path& dir, const std::string& bytes) {
    std::string there;
    return !dir.empty() && files::Slurp(dir / GuestFile(), there) && there == bytes;
}

std::optional<std::wstring> OtherBackupWithProfiles(const std::wstring& main, const std::wstring& backup) {
    const fs::path root = SlotDir(main).parent_path();
    if (main.empty() || root.empty()) return std::nullopt;
    std::error_code ec;
    if (!fs::exists(root, ec)) return ec ? std::nullopt : std::optional<std::wstring>(L"");
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring name = it->path().filename().wstring();
        if (!StartsWith(name, main + L"_SUB_") || ::_wcsicmp(name.c_str(), backup.c_str()) == 0) continue;
        for (fs::directory_iterator file(it->path(), ec), last; !ec && file != last; file.increment(ec))
            if (::_wcsicmp(file->path().extension().c_str(), L".json") == 0 && !files::IsSaveRecord(file->path()))
                return name;
        if (ec) break;
    }
    return ec ? std::nullopt : std::optional<std::wstring>(L"");
}

bool StillStands(const std::wstring& main, const std::string& bytes) {
    if (Holds(SlotDir(main), bytes)) return true;
    for (const fs::path& dir : FamilyDirs(main))
        if (StartsWith(dir.filename().wstring(), main + L".kept-") && Holds(dir, bytes)) return true;
    return false;
}

void Sweep(const std::wstring& main, bool removeMain) {
    for (const fs::path& dir : FamilyDirs(main)) RemoveOurs(dir);
    std::error_code ec;
    if (removeMain) fs::remove(SlotDir(main), ec);
}

const char* ClearBackupFolder(const std::wstring& backup) {
    const fs::path dir = SlotDir(backup);
    if (dir.empty()) return "the backup has no profile folder to name";
    std::error_code ec;
    if (fs::is_directory(dir, ec)) {
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (::_wcsicmp(it->path().filename().c_str(), L"set.txt") != 0) {
                LogFolder(dir);
                return "the backup's profile folder holds files the drill did not plant";
            }
        }
        fs::remove(dir / L"set.txt", ec);
        fs::remove(dir, ec);
    }
    return fs::exists(dir, ec) ? "the backup's profile folder could not be removed" : nullptr;
}

void LogFolders(const std::wstring& main, const std::wstring& backup) {
    LogFolder(SlotDir(main));
    LogFolder(SlotDir(backup));
    for (const fs::path& dir : FamilyDirs(main))
        if (IsKeptFolder(dir)) LogFolder(dir);
}

}  // namespace coop::dev::guest_sets_drill::detail
