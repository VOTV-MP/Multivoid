// coop/mod_data/data_place.h -- the folder the mod keeps a file in, by the file's sort:
//   personal    PersonalDir()    the key, multivoid.ini, content_servers.txt, multivoid-players.txt,
//                                multivoid_servers, coop_players, skins\*.mvskin
//   downloaded  DownloadedDir()  content: what can be fetched again
//   remade      ue_wrap::paths::ModDataDir(), the package's folder: what the mod makes again
//
// The first two are the mod's folder unless the record beside the game's saves names another. They are settled
// once a process, by the first thread that asks, before the first config read: that start also makes a change
// of place the player ordered. It reads no config row. coop/mod_data/places.h has its steps.

#pragma once

#include "coop/mod_data/place_move.h"
#include "coop/mod_data/place_record.h"
#include "coop/mod_data/place_state.h"

#include <string>

namespace coop::data_place {

// The start's outcome, the start made at the first call. Any thread.
const State& Now();

// This player's own files. No trailing slash; empty when the mod has no data folder, or when the chosen one
// is not to be used (Now().trouble). Any thread.
const std::wstring& PersonalDir();

// The files that can be fetched again. No trailing slash; empty for no cache this time. Any thread.
const std::wstring& DownloadedDir();

// The download folder the player left, still to be emptied of the store's files; "" when there is none. The
// content store empties it and then says LeftDownloaded(). Any thread.
std::wstring LeavingDownloaded();
void LeftDownloaded();

// What a screen asks before an order: what stands in a folder.
coop::place_move::Look LookAt(const std::wstring& folder);

// The player's orders: each writes the record for a later start and moves nothing now. `to` is a folder or the
// mod's own; `how` is for the player's files. One at a time, any thread.
Answer ChangePersonal(const std::wstring& to, coop::place_record::How how);
Answer ChangeDownloaded(const std::wstring& to);
Answer CancelChange(Group group);

// The checks of this folder's decisions, on scratch folders in the mod's folder, once per process and only in a
// game the rig started: `data_place selftest: N/N PASS (M ms)`, or one `data_place selftest FAIL: <case>` per failing
// check. `walks` adds the longest ones, a stop and a second game at every write of a change (tens of seconds).
bool RunSelftest(bool walks);

}  // namespace coop::data_place
