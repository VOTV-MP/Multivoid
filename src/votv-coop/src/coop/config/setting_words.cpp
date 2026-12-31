// coop/config/setting_words.cpp -- the choices of the server rows shown as a combo and the words for a value. See
// setting_words.h.

#include "coop/config/setting_words.h"

#include "coop/config/config.h"
#include "l10n/l10n.h"

#include <algorithm>
#include <charconv>
#include <cstdio>

namespace coop::config::setting_words {
namespace {

namespace reg = coop::config_registry;

std::string Token(double value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.9g", value);
    return buf;
}

// The number a float row's text holds, 0 for none. Read with no locale, as the config prints it.
double Number(const std::string& text) {
    double value = 0.0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

// A distance in centimetres as the metres a player reads: "48 m", "0.5 m".
std::string MetresLabel(double cm) {
    char text[64];
    l10n::Fmt(text, sizeof(text), l10n::T("%s m"), Token(cm / 100.0).c_str());
    return text;
}

void PlayerLimit(const std::string&, std::vector<Choice>& out) {
    for (const char* n : {"2", "4", "8", "16"}) out.push_back({n, n});
}

void Relay(const std::string&, std::vector<Choice>& out) {
    out.push_back({"auto", l10n::T("Automatic"), true});
    out.push_back({"us", l10n::T("USA"), true});
    out.push_back({"eu", l10n::T("Europe"), true});
}

void Cheats(const std::string&, std::vector<Choice>& out) {
    out.push_back({"by_mode", l10n::T("By game mode"), true});
    out.push_back({"yes", l10n::T("Yes"), true});
    out.push_back({"no", l10n::T("No"), true});
}

void Sleep(const std::string&, std::vector<Choice>& out) {
    out.push_back({"host", l10n::T("Only the host sleeping"), true});
    out.push_back({"everyone", l10n::T("Everyone asleep"), true});
    out.push_back({"never", l10n::T("Never"), true});
}

// The distances 10, 25, 48, 100 and 200 m, the value in force as one more choice in its place when it is none of them, and
// Unlimited (the row's 0) last.
void Range(const std::string& now, std::vector<Choice>& out) {
    std::vector<double> cm = {1000.0, 2500.0, 4800.0, 10000.0, 20000.0};
    const double value = Number(now);
    if (value > 0.0 && std::find(cm.begin(), cm.end(), value) == cm.end())
        cm.insert(std::upper_bound(cm.begin(), cm.end(), value), value);
    for (const double v : cm) out.push_back({Token(v), MetresLabel(v)});
    out.push_back({"0", l10n::T("Unlimited"), true});
}

// One name of a set of holidays as the player reads it: the label of the choice that has it, else the name as it was typed,
// with no control characters, for the text may come from the host.
std::string HolidayName(const std::string& name, const std::vector<Choice>& known) {
    for (const Choice& c : known)
        if (c.token == name) return c.label;
    std::string plain;
    for (const char c : name)
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F) plain += c;
    return plain;
}

// By the date, None and the four holidays; a value that is none of these (several names) is one more choice, its label the
// names joined by ", ".
void Holidays(const std::string& now, std::vector<Choice>& out) {
    out.push_back({"auto", l10n::T("By the date"), true});
    out.push_back({"none", l10n::T("None"), true});
    out.push_back({"halloween", l10n::T("Halloween"), true});
    out.push_back({"christmas", l10n::T("Christmas"), true});
    out.push_back({"easter", l10n::T("Easter"), true});
    out.push_back({"april1st", l10n::T("April Fools"), true});
    if (now.empty() || std::any_of(out.begin(), out.end(), [&](const Choice& c) { return c.token == now; })) return;
    std::string names;
    size_t from = 0;
    while (from <= now.size()) {
        size_t comma = now.find(',', from);
        if (comma == std::string::npos) comma = now.size();
        const size_t b = now.find_first_not_of(' ', from);
        const size_t e = now.find_last_not_of(' ', comma == 0 ? 0 : comma - 1);
        if (b != std::string::npos && b < comma && e != std::string::npos && e >= b) {
            const std::string name = HolidayName(now.substr(b, e - b + 1), out);
            if (!name.empty()) names += (names.empty() ? "" : ", ") + name;
        }
        from = comma + 1;
    }
    out.push_back({now, names, true});
}

// The server rows shown as a combo.
struct Combo {
    const reg::Row* row;
    void (*choices)(const std::string& now, std::vector<Choice>& out);
};

const Combo* FindCombo(const reg::Row* row) {
    // A function-local table: the registry's handles are another file's objects, read here only after boot.
    static const Combo kCombos[] = {
        {reg::rows::net_max_players.row, &PlayerLimit},
        {reg::rows::net_relay.row, &Relay},
        {reg::rows::net_allow_player_cheats.row, &Cheats},
        {reg::rows::world_sleep_speedup.row, &Sleep},
        {reg::rows::voice_distance_cm.row, &Range},
        {reg::rows::world_holidays.row, &Holidays},
    };
    for (const Combo& c : kCombos)
        if (c.row == row) return &c;
    return nullptr;
}

// The row's choice that `value` is, into `out`; false for a row with no choices and for a value that is none of them. The value
// is compared in the spelling of the choices' tokens: two spellings of one value read the same.
bool FindChoice(const reg::Row* row, const std::string& value, Choice& out) {
    const Combo* combo = FindCombo(row);
    if (!combo) return false;
    const std::string token = row->kind == reg::Kind::String  ? Word(value)
                              : row->kind == reg::Kind::Float ? Token(Number(ResolvedText(*row, value)))
                                                              : ResolvedText(*row, value);
    std::vector<Choice> choices;
    combo->choices(token, choices);
    for (const Choice& c : choices) {
        if (c.token != token || c.label.empty()) continue;
        out = c;
        return true;
    }
    return false;
}

}  // namespace

std::string Word(const std::string& stored) {
    const size_t b = stored.find_first_not_of(" \t");
    if (b == std::string::npos) return "auto";
    const size_t e = stored.find_last_not_of(" \t");
    std::string w = stored.substr(b, e - b + 1);
    for (char& c : w)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return w;
}

void Choices(const reg::Row* row, const std::string& now, std::vector<Choice>& out) {
    out.clear();
    if (const Combo* combo = FindCombo(row)) combo->choices(now, out);
}

std::string Words(const reg::Row* row, const std::string& value) {
    if (!row || value.empty()) return value;
    if (row->kind == reg::Kind::Flag)
        return ResolvedText(*row, value) == "1" ? l10n::Tc("setting_value", "On") : l10n::Tc("setting_value", "Off");
    Choice choice;
    return FindChoice(row, value, choice) ? choice.label : value;
}

bool ReadsAsWords(const reg::Row* row, const std::string& value) {
    if (!row || value.empty()) return false;
    if (row->kind == reg::Kind::Flag) return true;
    Choice choice;
    return FindChoice(row, value, choice) && choice.worded;
}

}  // namespace coop::config::setting_words
