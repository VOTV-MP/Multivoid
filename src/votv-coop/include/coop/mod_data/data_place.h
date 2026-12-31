// coop/mod_data/data_place.h -- the folder the mod keeps a file in, by the file's sort:
//   personal    PersonalDir()    the key, multivoid.ini, content_servers.txt, multivoid-players.txt,
//                                multivoid-lightning.txt,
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

// What the record holds for a later start. Reads no disk. Any thread.
Ordered Pending();

// The mod's own folder, "" when it has no data folder, and whether `folder` is it. Any thread.
const std::wstring& ModFolder();
bool IsModFolder(const std::wstring& folder);

// The folder of the choice "Beside the game's saves", "" when Windows does not say where they are. Any thread.
std::wstring BesideSaves();

// What can be said of a folder while it is typed: its text and its drive's letter, no file is asked, so
// NotWritable and a short name come only with the order's answer. Any thread.
coop::place_rules::Refusal TypedRefusal(const std::wstring& folder);

// The folder the files would lie in when the player names `chosen`: itself when it is the mod's (by its text), is called
// `multivoid`, or (with `readMark`, which reads the disk) holds a folder's mark; else `multivoid` inside it.
std::wstring FolderFor(const std::wstring& chosen, bool readMark);

// The player's files that lie in `folder`, this account's. Reads the disk.
coop::place_move::Listing FilesIn(const std::wstring& folder);

// The checks of this folder's decisions, on scratch folders in the mod's folder, once per process and only in a
// game the rig started: `data_place selftest: N/N PASS (M ms)`, or one `data_place selftest FAIL: <case>` per failing
// check. `walks` adds the longest ones, a stop and a second game at every write of a change (tens of seconds).
bool RunSelftest(bool walks);

}  // namespace coop::data_place
