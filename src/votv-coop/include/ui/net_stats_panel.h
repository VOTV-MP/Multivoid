// ui/net_stats_panel.h -- the network stats: three lines of text in the lower right corner of the game's screen.
//
// The first line is the ping and the share of packets lost (a host's: the worst of its links), the second and third the
// rate and the session total, down and up. A UserWidget of our own on the viewport in the HUD's stat font, held through
// ui/native_surface while the switch is on, a peer is connected and the pause menu is closed; it takes no input. The
// numbers are coop::net::net_stats (the one counter owner); this file only writes them out.
// MTA precedent: CNetworkStats (reference/mtasa-blue/Client/mods/deathmatch/logic/) -- the ping, loss and byte rows.
//
// OFF by default. The switch is a row of the game's Settings screen, Multiplayer: Interface, and every player's (not a
// dev tool); it is multivoid.ini ui.netstats.

#pragma once

namespace coop::net { class Session; }

namespace ui::net_stats_panel {

// The ui.netstats row's resolved value (lazy read on first call). Any thread. A change is a config SetValue; the
// subscriber applies it.
bool Enabled();

// Follow the `ui.netstats` row: once, at boot.
void SubscribeRow();

// Once per game-thread pump tick. Returns at once, on atomic reads, unless the session published new numbers, the
// switch moved or the pause menu opened or closed; then the lines are written, shown or taken off the screen.
// `session` gives the peer's role; null before the harness has one.
void Tick(const coop::net::Session* session);

// What the last Tick left on the screen, for coop/dev/netstats_drill: whether the surface is on the viewport, the switch
// as that Tick saw it, the ping it wrote into the first line (-1 none) and the three text blocks, top to bottom (null
// while nothing is held). Game thread.
struct View {
    bool shown;
    bool enabled;
    int pingMs;
    void* line[3];
};
View Look();

}  // namespace ui::net_stats_panel
