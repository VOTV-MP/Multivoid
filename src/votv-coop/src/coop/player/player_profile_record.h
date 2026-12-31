// coop/player/player_profile_record.h -- what a set's folder says about itself: set.txt, the one thing that says whether
// the profiles beside it are the set of the save of its name, and the reading of a folder as one of its kinds. On paths
// the caller names. Defined in player_profile_record.cpp.
//
// Co-located with the units that use it: the store's sets and their selftest.

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::player_profile_store::record {

// The record's file name inside a set's folder.
inline constexpr const wchar_t* kFileName = L"set.txt";

// What a folder is. Whole, Behind and Strangers are written in the record. Without a record, a folder with a profile is
// Legacy (an older build wrote it: whole) and any other folder, or none, is Unknown. Unanswered: the record cannot be
// opened or the folder cannot be asked about, so nothing there is read, written or moved for now.
enum class Kind : uint8_t { Unknown, Legacy, Whole, Behind, Strangers, Unanswered };

struct Record {
    Kind state = Kind::Unknown;  // Whole, Behind or Strangers
    std::string cut;             // Whole: this state of the folder. Behind: the state of `from` that it stands for.
    std::wstring from;           // Behind: the slot whose set the save beside this folder has, "" for an empty set
    bool adopt = false;          // Behind: the copy under way is an adoption
    std::wstring adopted;        // Whole: the save the set was taken from, "" when it is the world's own
    bool told = false;           // Whole: the host has been told of that
};

struct Folder {
    Kind kind = Kind::Unknown;
    Record record;  // of a Whole, Behind or Strangers folder
};

// Whether a folder of this kind is read as a set: the record says so, or an older build left profiles and no record.
inline bool IsSet(Kind kind) { return kind == Kind::Whole || kind == Kind::Legacy; }

// Reads `dir`. A record that opens and is not one is taken as no record, and said unless `quiet`.
Folder Look(const std::filesystem::path& dir, bool quiet);

// Writes `record` as the record of `dir`, which must exist: atomically, on disk when this returns true. A failure is
// said unless `quiet`, which a try made again passes.
bool Write(const std::filesystem::path& dir, const Record& record, bool quiet);

// A new id for a state of a folder: the time in milliseconds and a count.
std::string NewCut();

// A record of the Whole kind with a new id.
Record NewWhole();

}  // namespace coop::player_profile_store::record
