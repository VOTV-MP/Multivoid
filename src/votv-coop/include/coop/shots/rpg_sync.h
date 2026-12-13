#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::shots::rpg {

void Install();
void Tick(net::Session& session);
void OnPeerWorldReady(int slot);
uint32_t ViewerWorld(int slot);
void PrepareHandMirror(void* launcher);
void OnWorldChange(bool disconnecting);

bool DrillAim(bool redDirty, bool redFlags);
bool DrillRocketRotation(bool red);

}  // namespace coop::shots::rpg
