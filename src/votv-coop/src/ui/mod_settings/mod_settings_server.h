// ui/mod_settings/mod_settings_server.h -- what the "Multiplayer: Server" section reads and writes: the host's rules of the game,
// each through the server-row path (the one the /set command takes), with the registry's own label and description. A private header
// of ui/mod_settings (src tree). Game thread.

#pragma once

#include "mod_settings_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <cstdio>
#include <string>
#include <vector>

namespace ui::mod_settings::detail::server {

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

template <const CR::EnumRow& R>
struct Enum {
    static std::string Read() { return CF::ResolveEnum(R); }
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

// The value of a string combo's row as one of its words: no spaces round it, in lower case (the game reads the holidays so), and
// a blank one is "auto", the row's default. A set of several names keeps its names, in lower case.
inline std::string Word(const std::string& stored) {
    const size_t b = stored.find_first_not_of(" \t");
    if (b == std::string::npos) return "auto";
    const size_t e = stored.find_last_not_of(" \t");
    std::string w = stored.substr(b, e - b + 1);
    for (char& c : w)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return w;
}

// A string row shown as a combo. A joined player reads the session's value, as every row does. The host reads its own choice, the
// value below the session layer: the session holds what the game resolved from it (the holidays' "by the date" is a set there),
// and showing that would turn the choice into the set the game picked.
template <const CR::StringRow& R>
struct Pick {
    static std::string Read() {
        return Word(CF::SessionLayerSide() == CF::SessionSide::Client ? CF::ResolveString(R) : CF::ResolveStringBelowSession(R));
    }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

template <const CR::StringRow& R>
struct Text {
    static std::string Read() { return CF::ResolveString(R); }
    static bool Write(const std::string& t) { return Accepted(CF::SetServerRow(R.row, t.c_str())); }
};

// The choices of the combos.
void OptionsPlayerLimit(std::vector<Option>& out);
void OptionsSleep(std::vector<Option>& out);
// The distances 10, 25, 48, 100 and 200 m, the row's current value as one more choice in its place when it is none of them, and
// Unlimited (the row's 0) last. It runs at every fill, so the extra choice leaves with the value.
void OptionsRange(std::vector<Option>& out);
// By the date, None and the four holidays; a value that is none of these (several names) is one more choice, its
// label the names joined by ", ". It runs at every fill, so the extra choice leaves with the value.
void OptionsHolidays(std::vector<Option>& out);

// The line at the head of the section, by the session's side: its msgid, null for a Client (the section is not shown to one).
const char* Head(CF::SessionSide side);

}  // namespace ui::mod_settings::detail::server
