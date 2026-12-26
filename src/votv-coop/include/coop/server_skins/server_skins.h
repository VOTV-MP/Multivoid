// coop/server_skins/server_skins.h -- the skin file the host wears, given to its guests.
//
// The host offers one file at a time: the one it wears now, when its own library holds it as ready and not adult. A
// SkinRow (coop/server_skins/skin_row) names it by id and title, a guest asks for it through coop/content_fetch as for
// any custom content, and the skin record (coop/net/skin_record) says which player wears it. A guest dresses the host's
// body from the file it received and from nothing in its own folder. What the body code and the screens ask goes through
// coop/player/file_skin_source, so nothing there includes this module. The shape is Source's sprays: a player's own file,
// named by its hash, that others download and keep (c_te_playerdecal.cpp:182).
//
// Game thread.

#pragma once

#include "coop/content_fetch/fetch_types.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::server_skins {

// Once, at boot: the kind is registered with the content modules, its lane with coop/content_policy/content_lanes (the
// tick, a joiner's row, the SkinRow message, the ends), and the body code's seam and the local pick are set.
void Install();

// The row's pure cases, at boot. Runs once; true when every check passed.
bool RunSelftest();

// [dev] What a drill reads.
namespace dev {
bool HostEntry(coop::content_fetch::Id& id);             // host: the id of the file given out, false with none
bool GuestRow(coop::content_fetch::Id& id, bool& held);  // guest: the row that stands, and whether its file landed
std::string DeniedRule();                                // guest: why the last denied ask was denied
std::string RefusedRule();                               // guest: why the last refused file was refused
bool RefusedAsAdult();                                   // guest: that it was refused for its adult mark
uint32_t SaidShared();  // host: how often "Guests can download the skin file you wear" was said
uint32_t SaidAdult();   // host: how often "adult skins are not shared yet" was said
}  // namespace dev

}  // namespace coop::server_skins
