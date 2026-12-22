// coop/session/session_ended.h -- the list of session-scoped surfaces that close when a session ends.
//
// TearDownSession (net_pump) calls it once per session end, so the ui layer's panels that hold session
// text are closed without coop naming them. Not DisconnectAll, which also runs on a host whose client left
// while the host keeps its UI: this is the session's own end.
//
// Thread: the game thread (TearDownSession asserts it), once per session end.
// Order: the order the surfaces were added, called where the two Close calls stood in TearDownSession,
//   after the nameplates' reset and before the peer-leave edges are suppressed.
// Add sites: the top of ui::imgui_overlay::Init, which the boot sequence runs once before any session can
//   exist: chat_input::Close, then voice_panel::Close; then ui::pause_players::Install (harness boot, after the overlay's Init):
//   the pause menu's Players page; then ui::host_tools::spawn_menu_tools::Install (harness boot): the spawn menu's
//   switch. A session cannot end before that, so no replay.

#pragma once

#include "coop/subscription/subscriber_list.h"

namespace coop::session_ended {

extern subscription::SubscriberList<> surfaces;

}  // namespace coop::session_ended
