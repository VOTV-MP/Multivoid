// ui/net_stats_panel.h -- the network lines in the lower right corner of the game's screen: the download of custom
// content, then the network stats.
//
// Of the stats, the first line is the ping and the share of packets lost (a host's: the worst of its links), the second
// and third the rate and the session total, down and up. Above them a fourth line stands while custom content is coming
// down (coop/content_policy/transfer_hud), whatever the switch says. A UserWidget of our own on the viewport in the HUD's
// stat font, held through ui/native_surface while the switch is on or a download runs, a peer is connected and the pause
// menu is closed; it takes no input. The stats' numbers are coop::net::net_stats (the one counter owner); this file only
// writes them out. MTA precedent: CNetworkStats (reference/mtasa-blue/Client/mods/deathmatch/logic/) -- the ping, loss
// and byte rows.
//
// The stats are OFF by default. The switch is a row of the game's Settings screen, Multiplayer: Interface, and every
// player's (not a dev tool); it is multivoid.ini ui.netstats.

#pragma once

namespace coop::net { class Session; }

namespace ui::net_stats_panel {

// The ui.netstats row's resolved value (lazy read on first call). Any thread. A change is a config SetValue; the
// subscriber applies it.
bool Enabled();

// Follow the `ui.netstats` row: once, at boot.
void SubscribeRow();

// Once per game-thread pump tick. Returns at once, on atomic reads, unless the session or a download published new numbers,
// the switch moved, the pause menu opened or closed or a download began or ended; then the lines are written, shown or taken
// off the screen. `session` gives the peer's role; null before the harness has one.
void Tick(const coop::net::Session* session);

// What the last Tick left on the screen, for coop/dev/netstats_drill and coop/dev/picture_drill_line: whether the surface
// is on the viewport and whether it is held at all, the switch as that Tick saw it, the ping it wrote (-1 none), the three stats blocks, top to bottom,
// and the download's block above them (null while nothing is held). Game thread.
struct View {
    bool shown;
    bool held;
    bool enabled;
    int pingMs;
    void* line[3];
    void* transfer;
};
View Look();

}  // namespace ui::net_stats_panel
