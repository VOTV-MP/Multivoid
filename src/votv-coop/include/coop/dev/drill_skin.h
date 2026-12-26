// coop/dev/drill_skin.h -- a skin change a drill makes for its line: the others say one only when the skin they see moves, so each
// announce names another shipped skin than the last, and never the player's own pick, which they see first. What the player
// wears here and the ini's pick stay; the others see the drill's skin until the session ends. Game thread.

#pragma once

#include "coop/config/config.h"
#include "coop/player/skin_registry.h"
#include "coop/session/player_handshake.h"

#include <string>

namespace coop::dev::drill_skin {

inline void AnnounceAnother(coop::net::Session& session) {
    static std::string s_last;
    const std::string own = coop::config::ReadPlayerSkin();
    for (const coop::skins::ShippedSkin& skin : coop::skins::ShippedSkins()) {
        if (own == skin.name || s_last == skin.name) continue;
        s_last = skin.name;
        coop::player_handshake::AnnounceLocalSkin(session, coop::skins::RecordOf(s_last, {}));
        return;
    }
}

}  // namespace coop::dev::drill_skin
