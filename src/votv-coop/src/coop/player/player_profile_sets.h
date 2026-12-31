// coop/player/player_profile_sets.h -- the profile store's file work where a set meets a save name: a loaded world's
// folder made sure of, a set brought to another name, a new save taking a name. No stored file is ever deleted: it is
// moved into a `<slot>.kept-<seconds>` folder beside the sets. On folders the caller names, so the boot selftest runs it
// on scratch folders. Defined in player_profile_sets.cpp.
//
// Co-located with the units that use it: the store and its selftest.

#pragma once

#include "coop/player/player_profile_types.h"  // SetFiles, what a backup takes of a set
#include "player_profile_record.h"  // co-located: the line a `behind` folder carries

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::player_profile_store::sets {

// A folder of slots, one folder per save name.
struct Slots {
    std::filesystem::path folder;  // "" = the mod has no folder
    std::filesystem::path saves;   // the game's folder of save files, asked for their times
    bool quiet = false;            // a failure is not said: a selftest, or a try that was already said
    int stopAfter = 0;             // a selftest's: Bring answers false once this many of its steps have run; 0 = all
};

// Whether two slot names are one, as the file system compares them.
bool SameSlot(const std::wstring& a, const std::wstring& b);

// The main save of a slot name: what stands before a trailing _SUB_<digits>, else the whole name.
std::wstring MainOf(const std::wstring& slot);

// The folder of one slot's set, empty when the name is not one folder's, the mod has no folder, or the folder is
// left alone.
std::filesystem::path Dir(const Slots& at, const std::wstring& slot);

// Whether a new save could neither mark nor clear the folder: this process reads and writes nothing there.
bool LeftAlone(const Slots& at, const std::wstring& slot);

enum class How : uint8_t { Follow, Adoption };

// Makes `to` hold the set of `from`, which is a whole set's folder, or "" for a world with no set yet. What `to` held of
// another state is moved aside. `ownCut` is the record id the loaded world left in `to` when it last brought or cut it,
// "" for none: only while the folder still has that id are its namesakes replaced without a kept copy. An Adoption leaves
// the source's save record behind. False leaves `to` marked as behind (or untouched), and the same call later does the
// rest.
bool Bring(const Slots& at, const std::wstring& from, const std::wstring& to, How how, const std::string& ownCut);

// Ready: the folder of `slot` is a whole set now. NoSet: nothing is read or written there in this run. Failed: not now,
// ask again.
enum class Resolved : uint8_t { Ready, NoSet, Failed };

// The set of a loaded world, before the first read, cut or follow: a folder left behind is finished, or a set is taken
// from the same main save's folders for a save that has none.
Resolved Resolve(const Slots& at, const std::wstring& slot);

// The game copied the save `from` under the name `to` (its save list's Duplicate): the source's set is made sure of
// (Resolve) and then brought beside the copy. False: the source gives no set now, or `to` is left marked behind and is
// finished when it is next loaded.
bool Duplicate(const Slots& at, const std::wstring& from, const std::wstring& to);

// The `behind` line that a save of the set standing at `source` ("" for an empty set) writes beside its file while the
// set cannot go there: the state of `source` as it stands, and `source`'s own line while that is behind itself.
record::Record LineFor(const Slots& at, const std::wstring& source);

// Writes `line` as the record of the folder of `written`, `source` being where the set it speaks of is. True when the
// folder says it now, said it already, or holds the very set the line names: a line that names `written` itself is true
// there only while the folder is whole under the line's id, and else the folder is left behind `source`.
bool Mark(const Slots& at, const std::wstring& written, const record::Record& line, const std::wstring& source);

// The record of `slot`'s folder before profiles of this save are written there, or beside a save that changes none: a
// new id when `writesProfiles`. False when the folder is not one to write into.
bool BeginCut(const Slots& at, const std::wstring& slot, bool writesProfiles);

// The save the set of `slot` was taken from and the host has not been told of, "" for none; and that it has been.
std::wstring Untold(const Slots& at, const std::wstring& slot);
void Told(const Slots& at, const std::wstring& slot);

// The name `slot` is a new save's: every stored file under it is moved aside, and the folder is recorded as the new
// world's, empty. A folder that can be neither marked nor cleared is left alone from then on, until a later new save of
// the name clears it. Returns the files moved.
size_t Forget(const Slots& at, const std::wstring& slot);

// What a backup made while the save `slot` is hosted takes: that save's set and its main save's, the profile files and
// the record of each, one without a file left out. False when a folder could not be read to its end.
bool ForBackup(const Slots& at, const std::wstring& slot, std::vector<SetFiles>& out);

}  // namespace coop::player_profile_store::sets
