// ui/mod_settings/mod_settings_cheats.cpp -- see mod_settings_cheats.h.

#include "mod_settings_cheats.h"
#include "mod_settings_binds_detail.h"
#include "ui/mod_settings/mod_settings.h"

#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/game_mode.h"
#include "ui/mod_keys.h"

namespace ui::mod_settings::detail::cheats_row {
namespace {

namespace CR = coop::config_registry;
namespace WI = ue_wrap::world_identity;

// The switch as the screen shows it: the staged value, else the stored one.
bool SwitchShownOn() {
    size_t n = 0;
    const Entry* entries = Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (HasValue(entries[i]) && entries[i].row == CR::rows::net_cheats.row) return ChosenToken(i, entries[i]) == "1";
    return false;
}

bool SandboxWorld() {
    return WI::CurrentWorldKind() == WI::WorldKind::Gameplay &&
           ue_wrap::game_mode::ReadLocal() == ue_wrap::game_mode::kSandbox;
}

// The rows that speak of the players' cheats: the guests' cheat row, the host's line to everyone when a player uses one,
// and each player's place for that line.
bool AboutPlayersCheats(const coop::config_registry::Row* row) {
    return row == CR::rows::net_allow_player_cheats.row || row == CR::rows::chat_player_cheats.row ||
           row == CR::rows::ui_messages_cheats.row;
}

}  // namespace

bool State(const Entry& e, RowState& out) {
    if (!HasValue(e) || !AboutPlayersCheats(e.row)) return false;
    // The scope's answer first: it hides a server row from a guest.
    out = ScopeState(e, coop::config::SessionLayerSide());
    out.shown = out.shown && CheatRowShown(e.row, SwitchShownOn());
    return true;
}

void OnStaged(size_t index) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (index < n && HasValue(entries[index]) && entries[index].row == CR::rows::net_cheats.row) ApplyStates();
}

}  // namespace ui::mod_settings::detail::cheats_row

namespace ui::mod_settings {

void InstallCheatKeys() {
    ui::mod_keys::SetSwitchProbe(&detail::cheats_row::SwitchShownOn);
    // The Binds screen may stand while the switch moves (a guest's, under the host's hand): its cheat lines follow.
    coop::cheats::world_cheats::AddChangeListener([](bool) { detail::binds::RefreshShown(); });
}

bool CheatRowShown(const coop::config_registry::Row* row, bool cheatsOn) {
    namespace CR = coop::config_registry;
    if (row == CR::rows::net_cheats.row) return cheatsOn;
    if (detail::cheats_row::AboutPlayersCheats(row)) return cheatsOn || detail::cheats_row::SandboxWorld();
    return true;
}

}  // namespace ui::mod_settings
