// coop/mod_environment/mods_notice.cpp -- see coop/mod_environment/mods_notice.h.

#include "coop/mod_environment/mods_notice.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/session/rig_ready.h"
#include "l10n/l10n.h"

#include <algorithm>
#include <cstring>

namespace coop::mods_notice {
namespace {

namespace ME = ::coop::mod_environment;

constexpr size_t kNamed = 3;       // the line names this many mods, then counts the rest
constexpr size_t kLeadChars = 33;  // the words before the first name
constexpr size_t kLineChars = 100; // the game's hint row does not wrap, so the line is broken here

uint32_t g_said = 0;  // game thread

// Codepoints, the width a row takes in the game's monospace hint font.
size_t Chars(const std::string& utf8) {
    return static_cast<size_t>(std::count_if(utf8.begin(), utf8.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}

// The first kNamed mods, then how many more and where the whole list stands, broken between items where a line would run too long.
std::string Named(const std::vector<ME::OtherMod>& others) {
    std::vector<std::string> parts;
    for (size_t i = 0; i < others.size() && i < kNamed; ++i) parts.push_back(ME::NameAndVersion(others[i]));
    if (others.size() > kNamed) {
        char more[96];
        const size_t rest = others.size() - kNamed;
        if (l10n::Fmt(more, sizeof(more), l10n::Tn("and %d more (Settings, Multiplayer: Help)", "and %d more (Settings, Multiplayer: Help)", rest),
                      static_cast<int>(rest)) >= 0)
            parts.push_back(more);
    }
    std::string out;
    size_t line = kLeadChars;
    for (const std::string& part : parts) {
        if (!out.empty()) {
            const bool fits = line + 2 + Chars(part) <= kLineChars;
            out += fits ? ", " : ",\n";
            line = fits ? line + 2 : 0;
        }
        out += part;
        line += Chars(part);
    }
    return out;
}

}  // namespace

void Install() {
    coop::rig_ready::milestones.Add(&OnMilestone);
}

void OnMilestone(const char* milestone) {
    if (!milestone || (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "joined") != 0)) return;
    TellIfChanged(ME::Others());
}

std::string SetText(const std::vector<ME::OtherMod>& others) {
    std::string out;
    for (const ME::OtherMod& m : others) {
        if (!out.empty()) out += "; ";
        out += ME::NameAndVersion(m);
    }
    return out;
}

bool TellIfChanged(const std::vector<ME::OtherMod>& others) {
    const std::string set = SetText(others);
    if (set == coop::config::ResolveString(coop::config_registry::rows::mods_told)) return false;
    if (!others.empty()) {
        char line[2048];
        if (l10n::Fmt(line, sizeof(line),
                      l10n::T("Other mods run beside Multivoid: %s.\nWe have not tested them in co-op. If something is slow or "
                              "breaks, try without them first."),
                      Named(others).c_str()) < 0)
            return false;
        if (!coop::hint_feed::Say(line, coop::hint_feed::Kind::HostNotice)) return false;
        ++g_said;
    }
    coop::config::SetValue(coop::config_registry::rows::mods_told, set.c_str());
    return !others.empty();
}

uint32_t SaidCount() { return g_said; }

}  // namespace coop::mods_notice
