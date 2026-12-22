// ui/mod_settings/mod_settings_host_rows.h -- what the host's rows read and write, in whichever section they stand: the host's
// rules of the game, each through the server-row path (the one the /set command takes), with the registry's own label and
// description, and the head lines of the two sections that hold only such rows. A private header of ui/mod_settings (src tree).
// Game thread.

#pragma once

#include "mod_settings_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/config/setting_words.h"

#include <cstdio>
#include <string>
#include <vector>

namespace ui::mod_settings::detail::host_rows {

namespace CR = coop::config_registry;
namespace CF = coop::config;

inline bool Accepted(CF::SetResult r) { return r != CF::SetResult::Refused; }

// What a row's value is read as and written as. The game's Reset leaves every one of these rows alone (they are rules other people
// live under), so none has a reset.
template <const CR::FlagRow& R>
struct Flag {
    static std::string Read() { return CF::ResolveFlag(R) ? "1" : "0"; }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

// An enum row's token. A fail-closed row whose saved value cannot be read shows no choice, as in the player's own sections.
inline std::string EnumToken(const CR::EnumRow& row) { return CF::ResolveEnum(row); }
inline std::string EnumToken(const CR::FailClosedEnumRow& row) {
    std::string token;
    return CF::ResolveFailClosed(row, token) == CF::FailClosedRead::Value ? token : std::string();
}

template <const auto& R>
struct Enum {
    static std::string Read() { return EnumToken(R); }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

// A float row shown as a combo of distances: its token is the value in centimetres, as the row stores it.
template <const CR::FloatRow& R>
struct Metres {
    static std::string Read() {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(CF::ResolveFloat(R)));
        return buf;
    }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

// A string row shown as a combo. A joined player reads the session's value, as every row does. The host reads its own choice, the
// value below the session layer: the session holds what the game resolved from it (the holidays' "by the date" is a set there),
// and showing that would turn the choice into the set the game picked.
template <const CR::StringRow& R>
struct Pick {
    static std::string Read() {
        return CF::setting_words::Word(CF::SessionLayerSide() == CF::SessionSide::Client ? CF::ResolveString(R)
                                                                                         : CF::ResolveStringBelowSession(R));
    }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

template <const CR::StringRow& R>
struct Text {
    static std::string Read() { return CF::ResolveString(R); }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

// An int row in a text box. What is not a number of the row's range is refused by the row itself, and the box shows the old value.
template <const CR::IntRow& R>
struct Number {
    static std::string Read() { return std::to_string(CF::ResolveInt(R)); }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

// The choices of the combos, listed in coop/config/setting_words.
void OptionsPlayerLimit(std::vector<Option>& out);
void OptionsCheats(std::vector<Option>& out);
void OptionsSleep(std::vector<Option>& out);
// The distances 10, 25, 48, 100 and 200 m, the row's current value as one more choice in its place when it is none of them, and
// Unlimited (the row's 0) last. It runs at every fill, so the extra choice leaves with the value.
void OptionsRange(std::vector<Option>& out);
// By the date, None and the four holidays; a value that is none of these (several names) is one more choice, its
// label the names joined by ", ". It runs at every fill, so the extra choice leaves with the value.
void OptionsHolidays(std::vector<Option>& out);

// The line at the head of the Hosting section and of the Co-op rules section, by the session's side: its msgid, null for a
// Client, who sees neither section.
const char* HostingHead(CF::SessionSide side);
const char* CoopRulesHead(CF::SessionSide side);

}  // namespace ui::mod_settings::detail::host_rows
