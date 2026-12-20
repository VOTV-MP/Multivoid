// ui/pause_players/pause_players_state.cpp -- see ui/pause_players/pause_players_state.h. Also the drill's red switch, which
// every part reads.

#include "ui/pause_players/pause_players_state.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ui/pause_players/pause_players_dev.h"

#include <string>

namespace ui::pause_players {
namespace page_state {
namespace {

Probe g_live = nullptr;
Probe g_shown = nullptr;
bool  g_bandAnyShown = false;

}  // namespace

void SetPageProbes(Probe live, Probe shown) {
    g_live = live;
    g_shown = shown;
}

bool PageLive() { return g_live && g_live(); }
bool PageShown() { return g_shown && g_shown(); }

void SetBandAnyShown(bool on) { g_bandAnyShown = on; }
bool BandAnyShown() { return g_bandAnyShown; }

}  // namespace page_state

namespace dev {

bool Red(const char* arm) {
    static const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::pause_players_drill);
    return v == std::string(arm) + "_red";
}

}  // namespace dev
}  // namespace ui::pause_players
