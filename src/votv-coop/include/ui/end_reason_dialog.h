// ui/end_reason_dialog.h -- the "could not connect" / "disconnected" dialog, a native one (ui/native_dialog). Shown over the
// main-menu server browser when a browser JOIN could not be established (a dead or ghost host, the server list unreachable, a
// refusal), and over the menu or the world when a session ended after the join (a kick, a ban, the host quitting, the link
// lost). The NOTICE is owned by coop::join_progress -- Fail, RefuseJoin and NoteDisconnect stash it; this file opens the dialog
// when the notice appears and closes it when it clears. Dependency direction is ui -> session; join_progress never calls ui, it
// announces a change through its notice listener. A user CANCEL sets no notice, so cancelling a join is silent. Every notice
// carries its stable code (coop/net/end_reason), shown so a player can paste it into a report; "Report a bug" beside OK
// takes the notice as read and opens the report window with the code already written.

#pragma once

namespace ui::end_reason_dialog {

// Registers the notice listener (any thread, idempotent; the harness calls it at boot).
void Init();

// True while a notice is pending acknowledgement (join_progress holds it). Lock-free, any thread.
bool IsOpen();

}  // namespace ui::end_reason_dialog
