// ui/mod_settings/mod_settings_row_rules.cpp -- see mod_settings_row_rules.h. A closed row keeps what is staged for it, shows its
// own value and says under the pointer how to open it; a row that means nothing in the chosen mode is hidden.

#include "mod_settings_row_rules.h"

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_cheats.h"
#include "mod_settings_mic_level.h"
#include "mod_settings_nameplates.h"
#include "mod_settings_part.h"
#include "mod_settings_profile.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/message_rules.h"
#include "coop/voice/voice_chat.h"  // EchoUnavailable
#include "l10n/mark.h"

namespace ui::mod_settings::detail::row_rules {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;

bool g_devNoMessageRule = false;   // the drill's red: no Messages row closes

void Close(RowState& out, const char* why) {
    out.enabled = false;
    out.keepStaged = true;
    out.why = why;
}

// The voice rows that do nothing under another row's choice: with voices in the game's own sound the game picks the device,
// echo cancellation hears only that sound, and the threshold opens the microphone only when voice chat is on and talking is by
// voice activation. Echo cancellation also closes in a game version whose sound it cannot hear.
bool Voice(const Entry& e, CF::SessionSide side, ChosenFn chosen, RowState& out) {
    if (e.row == CR::rows::voice_echo_cancellation.row) {
        out = ScopeState(e, side);
        if (coop::voice_chat::EchoUnavailable())
            Close(out, L10N_MARK("Not available with this version of the game."));
        else if (chosen(CR::rows::voice_through_game.row) != "1")
            Close(out, L10N_MARK("To use this, turn on 3D voice through the game's audio."));
        return true;
    }
    if (e.row == CR::rows::voice_output_device.row) {
        out = ScopeState(e, side);
        if (chosen(CR::rows::voice_through_game.row) == "1")
            Close(out, L10N_MARK("To choose a device here, turn off 3D voice through the game's audio."));
        return true;
    }
    if (e.row != CR::rows::voice_threshold_db.row || mic_level::Shown(chosen)) return false;
    out = {false, false, true};
    return true;
}

// A Messages row does nothing while the host's rule over it is off. A guest reads the rule in force; the host, and a player
// with no session, the choice standing on this page, staged or not.
bool Messages(const Entry& e, CF::SessionSide side, ChosenFn chosen, RowState& out) {
    const CR::FlagRow* const rule = CF::HostRowOf(e.row);
    if (!rule || g_devNoMessageRule) return false;
    out = ScopeState(e, side);
    const bool guest = side == CF::SessionSide::Client;
    if (guest ? CF::ResolveFlag(*rule) : chosen(rule->row) != "0") return true;
    // Neither sentence says who did it: the host may have, or a guest trusted with the rules.
    Close(out, guest ? L10N_MARK("These messages are off for everyone in this game.")
                     : L10N_MARK("These messages are off for everyone: the switch is further down this page."));
    return true;
}

// Asked in this order: the first rule that answers for a row wins.
bool State(const Entry& e, CF::SessionSide side, ChosenFn chosen, RowState& out) {
    return cheats_row::State(e, out) || nameplates::ElementState(e, out) || Voice(e, side, chosen, out) ||
           Messages(e, side, chosen, out);
}

// The rows whose choice moves another row's state: a meter's, the backup skin's and the rules' here.
bool Reads(const CR::Row* row) {
    return mic_level::Reads(row) || profile::Reads(row) || row == CR::rows::voice_through_game.row || CF::IsMessageRule(row);
}

}  // namespace

void Register() { part::RegisterRules(&State, &Reads); }

}  // namespace ui::mod_settings::detail::row_rules

namespace ui::mod_settings {

void DevNoMessageRule(bool on) { detail::row_rules::g_devNoMessageRule = on; }

}  // namespace ui::mod_settings
