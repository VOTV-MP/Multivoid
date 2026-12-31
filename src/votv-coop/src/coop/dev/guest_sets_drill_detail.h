// coop/dev/guest_sets_drill_detail.h -- the drill's work on profile folders (see coop/dev/guest_sets_drill.h): the made-up
// guest's file planted, looked for, listed and removed. Defined in guest_sets_drill_files.cpp.
//
// Co-located with the drill.

#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace coop::dev::guest_sets_drill::detail {

// Whether `name` begins with `head`, ignoring case, as the file system names files and folders.
bool StartsWith(const std::wstring& name, const std::wstring& head);

// The folder of one slot's profiles, empty when the store names none.
std::filesystem::path SlotDir(const std::wstring& slot);

// The text of the guest's profile file: an empty profile, or a later state of the same guest.
std::string ProfileText(bool later);

// Writes `text` as the guest's file of `slot`, the folder made when it is absent; `madeDir`, when given, is set if it was.
bool Plant(const std::wstring& slot, const std::string& text, bool* madeDir = nullptr);

// Whether the guest's file in `dir` holds exactly `bytes`.
bool Holds(const std::filesystem::path& dir, const std::string& bytes);

// The backup of `main`, other than `backup`, whose profile folder holds a guest's file: its name, "" when there is none, and
// nothing when the folders could not be read. It asks the profile folders, which can be read at boot, before the saves' can.
std::optional<std::wstring> OtherBackupWithProfiles(const std::wstring& main, const std::wstring& backup);

// Whether `bytes` stand under the main slot, or in a folder its files were set aside to.
bool StillStands(const std::wstring& main, const std::string& bytes);

// Removes the guest's files from the folders of the main slot's world: its own, its backups' and those set aside from
// either. With `removeMain` the main slot's folder goes too, if nothing is left in it.
void Sweep(const std::wstring& main, bool removeMain);

// The backup as a save an older build left without profiles: its record and then its folder go. Null when it stands so,
// else why it does not; a folder holding anything but the record is left as it is, and listed.
const char* ClearBackupFolder(const std::wstring& backup);

// The files of the main slot's folder, the backup's and those set aside, for a FAIL's log.
void LogFolders(const std::wstring& main, const std::wstring& backup);

}  // namespace coop::dev::guest_sets_drill::detail
