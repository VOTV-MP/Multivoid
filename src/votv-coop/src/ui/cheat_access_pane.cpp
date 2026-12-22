// ui/cheat_access_pane.cpp -- the client's cheats right as the menu read it this frame, for the panes that show it.
//
// The host decides the right from its setting net.allow_player_cheats ("Let players use cheats") and its entry for the
// player (coop/cheats/cheat_rights), and sends it as a bit. The setting's one control is its row in
// Settings > Multiplayer: Co-op rules, which changes it the way a typed /set does. This file only holds what ui/dev_menu
// read before it drew a pane on a client.

#include "ui/cheat_panes.h"

namespace ui::cheat_panes {

namespace {
CheatFrame g_frame;   // render thread
}  // namespace

void SetCheatFrame(const CheatFrame& f) { g_frame = f; }
const CheatFrame& CheatFrameNow() { return g_frame; }

}  // namespace ui::cheat_panes
