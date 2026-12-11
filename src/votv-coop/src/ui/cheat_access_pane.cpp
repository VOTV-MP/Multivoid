// ui/cheat_access_pane.cpp -- the cheat settings the menu reads once a frame, for the panes that show them.
//
// The host's switch for its players' cheat tools is the server setting net.allow_player_cheats ("Let players use
// cheats", off by default). Its one control is its row in F1 > Administration > Server settings, which changes it the
// way a typed /set does; this file only holds what the menu read of it this frame (ui/dev_menu fills it before it
// draws a pane on a client), so a pane can say whether the host allows cheats and whether the client's own right holds.

#include "ui/cheat_panes.h"

namespace ui::cheat_panes {

namespace {
CheatFrame g_frame;   // render thread
}  // namespace

void SetCheatFrame(const CheatFrame& f) { g_frame = f; }
const CheatFrame& CheatFrameNow() { return g_frame; }

}  // namespace ui::cheat_panes
