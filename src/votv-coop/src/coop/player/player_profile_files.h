// coop/player/player_profile_files.h -- what a profile FILE is: the names a set's files go by, how one is read and
// written as text, and how a profile of an older version is kept for good. On paths the caller names. Defined in
// player_profile_files.cpp.
//
// Co-located with the units that use it: the store, its sets and the drill of guests' sets.

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace coop::player_profile_store::files {

// A profile of an older version kept beside its conversion (KeepOriginal). Never read as anyone's profile.
bool IsKeptOriginal(const std::filesystem::path& file);

// A profile: <32 hex>.json or the .bak of one. The save's record is none.
bool IsProfile(const std::filesystem::path& file);

// The record of the save itself (kPaidAwardsId, player_profile_types.h): that file or the .bak of one. It goes where the
// set goes and is no player's profile.
bool IsSaveRecord(const std::filesystem::path& file);

// A profile that did not read, set aside for a person to rescue: <32 hex>.json or its .bak, then
// .unread-<digits>. It goes where the set goes, is never counted as one, written over or removed.
bool IsUnreadAside(const std::filesystem::path& file);

// The whole of `file`. A stream iterator stops at the first read error without setting badbit, so the bytes are checked
// against the size the file system gave before the read.
bool Slurp(const std::filesystem::path& file, std::string& bytes);

// The files in `dir` that go with a set. False when the directory could not be read to its end: a listing
// cut short is not the set, and a caller that removes what is "not in the set" must not act on one.
bool ProfileFilesIn(const std::filesystem::path& dir, std::vector<std::filesystem::path>& out);

// What a read of a stored file came to. CannotOpen: it is there, or may be, and gives no bytes now. Bad: it opens and
// is not a profile.
enum class Read : uint8_t { Absent, Ok, CannotOpen, Bad };

// Reads one stored file into `outBlob`. Defensive against a hand edit: requires the magic, a
// parseable hex blob and a matching FNV. Never throws, never returns unverified bytes. The host's count beside the blob (the
// field "money") goes into `outMoney`, empty when the file has no such field; it is read only for a file that reads.
Read ReadBlobFile(const std::filesystem::path& file, std::vector<uint8_t>& outBlob,
                  std::optional<std::string>* outMoney = nullptr);

// ReadBlobFile answered Ok.
bool ParseBlobFile(const std::filesystem::path& file, std::vector<uint8_t>& outBlob);

// The profile stored as `file`: the file itself, else its .bak when the file is bad or absent, never when it cannot be
// opened. `readFrom`, when given, is the one that gave the blob; `outMoney` as ReadBlobFile's, of that one.
Read ReadProfile(const std::filesystem::path& file, std::vector<uint8_t>& outBlob,
                 std::filesystem::path* readFrom = nullptr, std::optional<std::string>* outMoney = nullptr);

// The text of a profile file holding `blob`, with the count `money` beside it when there is one. It holds no quote or
// backslash: the reader takes it as it stands.
std::string FileText(const std::vector<uint8_t>& blob, const std::string& nickJson,
                     const std::optional<std::string>& money = std::nullopt);

// Writes the profile `blob` as `file`: the file there is first kept as its .bak, or, when it does not read, moved to a
// .unread- name (it must not take the good copy's place, and is not written over); both writes are atomic and to disk.
// Fails, with `why`, when the file there cannot be opened, or its copy or its move cannot be made.
bool WriteProfile(const std::filesystem::path& file, const std::vector<uint8_t>& blob, const std::string& nickJson,
                  std::string& why, const std::optional<std::string>& money = std::nullopt);

// What keeping one came to.
enum class Keep { Written, Already, Other, Failed };

// Keeps the older profile `blob` (`text` is its whole file) of `guid` in `dir` for good: as <guid>.v3.json, or beside a
// different one there as <guid>.v3-<hash>.json. `kept` is the name it stands under, or was refused under.
Keep KeepOriginalIn(const std::filesystem::path& dir, const std::string& guid, const std::string& text,
                    const std::vector<uint8_t>& blob, std::filesystem::path& kept, std::string& why);

}  // namespace coop::player_profile_store::files
