// ui/chat_pane.h -- the F1 > Interface > Chat content pane: the two chat-line preferences.
//
// Peer action notifications (a chat line when another player does a shared action) and skin change messages are
// LOCAL view preferences, each a registry row the checkbox sets; the host's own switch for the skin lines is a server
// setting. Render thread.

#pragma once

namespace ui::chat_pane {

// Draw the pane content (called from dev_menu's content child).
void Render();

}  // namespace ui::chat_pane
