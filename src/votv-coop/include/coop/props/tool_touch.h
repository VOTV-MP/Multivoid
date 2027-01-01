// coop/props/tool_touch.h -- what a sandbox tool does to a shared thing by one press: chrome, another mesh, another prop's row, a
// food's ripeness or temperature.
//
// 0.9.0n. tool_chromium_C, tool_modelManipulator_C, tool_foodRipe_C and tool_foodTemp_C do it in their init, the model manipulator
// one holds in the hand (prop_modelmanipulator_C) at its left button; each changed the presser's own copy alone.
//   CLIENT -- its press on a shared thing is cancelled and asked of the host (ToolTouch). A food's press runs, for its hint: the
//             host's condition comes over it either way.
//   HOST   -- judges the sender (alive, the sandbox menu's right for the toolgun, the tool in its hand, the sight the toolgun
//             lanes share), makes the touch on its own copy, keeps it by the thing's element id and tells everyone; its own press
//             is told after it ran. A food's condition crosses by coop/props/prop_food_sync. A joiner is told every touch.
// A press on a thing with no element id (the level's own walls) runs on this machine alone, as the properties tool's does. The
// game saves neither chrome nor mesh, nor do we. Game thread.

#pragma once

#include <cstddef>

namespace coop::net { class Session; struct ToolTouchPayload; }

namespace coop::tool_touch {

void Install(coop::net::Session* session);
void Tick();
void OnMsg(int senderSlot, const coop::net::ToolTouchPayload& p);
void SendJoin(int slot);
void OnDisconnect();

size_t Standing();   // [dev] the touches that stand on their things here

}  // namespace coop::tool_touch
