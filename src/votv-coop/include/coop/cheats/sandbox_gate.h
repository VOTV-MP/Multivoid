// coop/cheats/sandbox_gate.h -- CLIENT: a player without the host's right does not use the Sandbox menu. The one owner
// of the cancels: the spawn menu's key, its click, the cheat menu's key and the toolgun's two uses, each the game's own
// function refused at the script gate, and a menu already open is closed when the right goes (menuRightGone). The right
// is the grants bit the host sends (coop/session/local_grants); this machine judges neither the host's setting nor the
// world's mode.
// The spawn menu's key is refused only where the game itself would open the menu; the cheat menu's key is refused for
// every client. These are refusals inside the player's own game: a changed client is not covered. The dev red arm
// sandbox_gate_break acts only in a process the test rig started. Game thread.

#pragma once

#include "coop/subscription/subscriber_list.h"
#include "ue_wrap/core/script_gate.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::cheats::sandbox_gate {

// What was refused: the four cancels, and the close of a menu that was up when the right went.
enum class Route : uint8_t { MenuKey, Click, CheatKey, Gun, Close, Count };

// How many this session's module refused by `route`. The rights drill judges each cancel by it.
uint32_t Refusals(Route route);

// The subsystem install, asked on every tick: in a client's session the watches are armed, once.
void Install(coop::net::Session* session);

// The session ended: the watches are retired.
void OnDisconnect();

// The host's word left this player without the right, whether or not a menu is up. The spawn menu's switch adds itself
// at boot (ui/host_tools/spawn_menu_tools): it closes a menu that is up and turns itself off. Game thread, inside the
// grants bits' observer.
extern subscription::SubscriberList<> menuRightGone;

// The pre of the spawn menu's click (coop/props/prop_spawn_authoring): Cancel on a client without the right.
ue_wrap::script_gate::Verdict OnMenuClick();

}  // namespace coop::cheats::sandbox_gate
