// ui/mod_settings/mod_settings_host_rows.cpp -- the choices of the host rows' combos as the screen takes them (the words are
// coop/config/setting_words') and the head lines of the Hosting and the Co-op rules sections. See mod_settings_host_rows.h.

#include "mod_settings_host_rows.h"

#include "coop/commands/command_sync.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"
#include "l10n/mark.h"

namespace ui::mod_settings::detail::host_rows {
namespace {

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

void Fill(const CR::Row* row, const std::string& now, std::vector<Option>& out) {
    std::vector<CF::setting_words::Choice> choices;
    CF::setting_words::Choices(row, now, choices);
    for (const CF::setting_words::Choice& c : choices) out.push_back({c.token, Wide(c.label.c_str())});
}

}  // namespace

const char* ForEveryoneWords() { return L10N_MARK("(for everyone)"); }
const char* NowWords() { return L10N_MARK("(now: %s)"); }

namespace {
bool g_devWritesOwnFile = false;
}  // namespace

bool Put(const CR::Row* row, const std::string& token) {
    if (CF::SessionLayerSide() == CF::SessionSide::Client && !g_devWritesOwnFile) {
        coop::command_sync::SubmitToHost("set " + std::string(row->key) + " " + token);
        return true;
    }
    return CF::SetServerRow(row, token.c_str()) != CF::SetResult::Refused;
}

void DevOwnWrite(bool on) { g_devWritesOwnFile = on; }

void OptionsPlayerLimit(std::vector<Option>& out) { Fill(CR::rows::net_max_players.row, {}, out); }
void OptionsCheats(std::vector<Option>& out) { Fill(CR::rows::net_allow_player_cheats.row, {}, out); }
void OptionsSleep(std::vector<Option>& out) { Fill(CR::rows::world_sleep_speedup.row, {}, out); }
void OptionsRange(std::vector<Option>& out) { Fill(CR::rows::voice_distance_cm.row, Metres<CR::rows::voice_distance_cm>::Read(), out); }
void OptionsHolidays(std::vector<Option>& out) { Fill(CR::rows::world_holidays.row, Pick<CR::rows::world_holidays>::Read(), out); }

HeadText HostingHead(CF::SessionSide side) {
    switch (side) {
    case CF::SessionSide::None:
        return {L10N_MARK("For the games you host. Name, password and visibility are asked when you start one. Reset all does "
                          "not change these."),
                {}};
    case CF::SessionSide::Host:
        return {L10N_MARK("For the games you host. A change applies at once unless its description says otherwise. Reset all "
                          "does not change these."),
                {}};
    case CF::SessionSide::Client:
        break;
    }
    return {};
}

HeadText CoopRulesHead(CF::SessionSide side) {
    if (side != CF::SessionSide::Client) return {L10N_MARK("For everyone in the games you host. Reset all does not change these."), {}};
    size_t n = 0;
    const Entry* entries = Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (entries[i].section == kCoopRules && ScopeState(entries[i], side).shown)
            return {L10N_MARK("Co-op rules of %1$s's game. What you change here changes this game for everyone; your own "
                              "settings stay as they are."),
                    coop::text::ToUtf8(coop::roster_ledger::DisplayName(0))};
    return {};
}

}  // namespace ui::mod_settings::detail::host_rows
