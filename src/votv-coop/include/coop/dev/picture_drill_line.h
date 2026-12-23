// coop/dev/picture_drill_line.h -- [dev] the download of a host's pictures is a line over the network lines (config row
// picture_drill_line, env VOTVCOOP_PICTURE_DRILL_LINE; on the client of a picture_drill arm that downloads, such as
// frame; the interface in English, ui.language=en; ui.netstats off).
//
// While coop/content_policy/transfer_hud is active, ui/net_stats_panel's download block must be on screen and hold
// "downloading pictures"; once the last picture arrived it must be gone or collapsed. `rig: VERDICT picture-line PASS`
// says both; FAIL at a second tick of a download that owed a line and had none, or a line that outlived it; INVALID
// when one such tick is all there was, when the panel could not show a line (the pause menu, no published connection),
// with ui.netstats on or with the interface not in English. The red (picture_drill_line_off) leaves the download out of
// the panel. A download no tick sees in flight says nothing. Lines tagged [PICTURE-LINE].

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::picture_drill_line {

// Every pump tick, right after ui/net_stats_panel's own, so both see the same download state. A latched read when off.
// Game thread.
void Tick(coop::net::Session* session);

// The session ended: the next one's download is judged anew. Game thread.
void OnDisconnect();

}  // namespace coop::dev::picture_drill_line
