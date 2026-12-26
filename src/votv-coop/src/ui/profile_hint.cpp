// ui/profile_hint.cpp -- see ui/profile_hint.h.

#include "ui/profile_hint.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/skin_registry.h"
#include "l10n/mark.h"

namespace ui::profile_hint {

namespace CF = coop::config;
namespace CR = coop::config_registry;

bool Due() {
    if (CF::ResolveString(CR::rows::net_nick) != CR::rows::net_nick.row->defS) return false;
    if (CF::ResolveString(CR::rows::nick_color) != CR::rows::nick_color.row->defS) return false;
    return coop::skins::IsStarterSkin(CF::ReadPlayerSkin());
}

const char* Text() { return L10N_MARK("Your name, its colour and your skin: Settings > Multiplayer: Profile."); }

}  // namespace ui::profile_hint
