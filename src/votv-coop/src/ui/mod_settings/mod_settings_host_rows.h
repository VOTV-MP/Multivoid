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

// A rule's new value. The host's goes to his own file and this game, answered as that write went; a joined player's is a
// line to the host, answered Saved: the host judges it, and the page shows what he then holds.
CF::SetResult Put(const CR::Row* row, const std::string& token);
void DevOwnWrite(bool on);   // Put writes a joined player's own file (a drill's red arm)

// What a row's value is read as and written as. The game's Reset leaves every one of these rows alone (they are rules other people
// live under), so none has a reset.
template <const CR::FlagRow& R>
struct Flag {
    static std::string Read() { return CF::ResolveFlag(R) ? "1" : "0"; }
    static CF::SetResult Write(const std::string& t) { return Put(R.row, t); }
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
    static CF::SetResult Write(const std::string& t) { return Put(R.row, t); }
};

// A float row shown as a combo of distances: its token is the value in centimetres, as the row stores it.
template <const CR::FloatRow& R>
struct Metres {
    static std::string Read() {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(CF::ResolveFloat(R)));
        return buf;
    }
    static CF::SetResult Write(const std::string& t) { return Put(R.row, t); }
};

// A string row shown as a combo, its token the word of the value in force.
template <const CR::StringRow& R>
struct Pick {
    static std::string Read() { return CF::setting_words::Word(CF::ResolveString(R)); }
    static CF::SetResult Write(const std::string& t) { return Put(R.row, t); }
};

template <const CR::StringRow& R>
struct Text {
    static std::string Read() { return CF::ResolveString(R); }
    static CF::SetResult Write(const std::string& t) { return Put(R.row, t); }
};

// An int row in a text box. What is not a number of the row's range is refused by the row itself, and the box shows the old value;
// an emptied box is the row's default, the number its hint shows.
template <const CR::IntRow& R>
struct Number {
    static std::string Read() { return std::to_string(CF::ResolveInt(R)); }
    static CF::SetResult Write(const std::string& t) {
        const bool blank = t.find_first_not_of(" \t") == std::string::npos;
        return Put(R.row, blank ? std::to_string(R.row->defI) : t);
    }
};

// The choices of the combos, listed in coop/config/setting_words.
void OptionsPlayerLimit(std::vector<Option>& out);
void OptionsRelay(std::vector<Option>& out);
void OptionsCheats(std::vector<Option>& out);
void OptionsSleep(std::vector<Option>& out);
// The distances 10, 25, 48, 100 and 200 m, the row's current value as one more choice in its place when it is none of them, and
// Unlimited (the row's 0) last. It runs at every fill, so the extra choice leaves with the value.
void OptionsRange(std::vector<Option>& out);
// By the date, None and the four holidays; a value that is none of these (several names) is one more choice, its
// label the names joined by ", ". It runs at every fill, so the extra choice leaves with the value.
void OptionsHolidays(std::vector<Option>& out);

// The line at the head of the Hosting section and of the Co-op rules section, by the session's side. A Client sees no
// Hosting section, and the Co-op rules one only where the host trusts him with a row of it: its line names the host.
HeadText HostingHead(CF::SessionSide side, bool rowStands);
HeadText CoopRulesHead(CF::SessionSide side, bool rowStands);

// What a rule's name carries beside its label (LabelOf): the msgid that a change of it is for everyone, and the one of the
// value it holds now, its %s.
const char* ForEveryoneWords();
const char* NowWords();

}  // namespace ui::mod_settings::detail::host_rows
