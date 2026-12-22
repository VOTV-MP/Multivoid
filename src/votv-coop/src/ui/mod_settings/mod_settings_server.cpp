// ui/mod_settings/mod_settings_server.cpp -- the choices of the "Multiplayer: Server" section's combos as the screen takes them (the
// words are coop/config/setting_words') and the line at its head. See mod_settings_server.h.

#include "mod_settings_server.h"

#include "coop/text/utf8_codec.h"
#include "l10n/mark.h"

namespace ui::mod_settings::detail::server {
namespace {

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

void Fill(const CR::Row* row, const std::string& now, std::vector<Option>& out) {
    std::vector<CF::setting_words::Choice> choices;
    CF::setting_words::Choices(row, now, choices);
    for (const CF::setting_words::Choice& c : choices) out.push_back({c.token, Wide(c.label.c_str())});
}

}  // namespace

void OptionsPlayerLimit(std::vector<Option>& out) { Fill(CR::rows::net_max_players.row, {}, out); }
void OptionsCheats(std::vector<Option>& out) { Fill(CR::rows::net_allow_player_cheats.row, {}, out); }
void OptionsSleep(std::vector<Option>& out) { Fill(CR::rows::world_sleep_speedup.row, {}, out); }
void OptionsRange(std::vector<Option>& out) { Fill(CR::rows::voice_distance_cm.row, Metres<CR::rows::voice_distance_cm>::Read(), out); }
void OptionsHolidays(std::vector<Option>& out) { Fill(CR::rows::world_holidays.row, Pick<CR::rows::world_holidays>::Read(), out); }

// The line at the head of the section, by the session's side: a msgid, or null for a Client, who sees none of the section.
const char* Head(CF::SessionSide side) {
    switch (side) {
    case CF::SessionSide::None:
        return L10N_MARK("Used when you host a game. Reset all does not change these.");
    case CF::SessionSide::Host:
        return L10N_MARK("You decide these for your game. A change applies at once unless its description says otherwise. "
                         "Reset all does not change these.");
    case CF::SessionSide::Client:
        break;
    }
    return nullptr;
}

}  // namespace ui::mod_settings::detail::server
