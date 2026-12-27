// coop/mod_data/data_place.h -- the folder the mod keeps a file in, by the file's sort:
//   personal    PersonalDir()    the key, multivoid.ini, content_servers.txt, multivoid-players.txt,
//                                multivoid_servers, coop_players, skins\*.mvskin
//   downloaded  DownloadedDir()  content: what can be fetched again
//   remade      ue_wrap::paths::ModDataDir(), the package's folder: what the mod makes again

#pragma once

#include <string>

namespace coop::data_place {

// This player's own files. No trailing slash; empty when the mod has no data folder. Resolved once a
// process. Reads no config row, so it serves the first config read. Any thread.
const std::wstring& PersonalDir();

// The files that can be fetched again. The same terms as PersonalDir().
const std::wstring& DownloadedDir();

}  // namespace coop::data_place
