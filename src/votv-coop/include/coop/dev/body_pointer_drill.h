// coop/dev/body_pointer_drill.h -- [dev] another player's body does not stop a click on a screen (`[dev] body_pointer_drill=pair|late`
// on the host; coop/player/body_pointer). The host puts the base computer on, opens its screen, sends slot 1 to stand before it and
// puts its own pointer behind slot 1's body, facing the screen. The pointer must meet the screen as the mod leaves that body, must not with the
// body set to stop it, and must with the body set to let it through: the last two say the body was in the way and nothing else was.
// `late` then stays in the screen until slot 2's body is made, which must let the pointer through too. At the end the host leaves the
// screen and every body must stop the pointer again. `rig: VERDICT bodyclick PASS|FAIL|INVALID`. Reds: body_pointer_red. Game thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::body_pointer_drill {

void Tick(coop::net::Session* session);

}  // namespace coop::dev::body_pointer_drill
