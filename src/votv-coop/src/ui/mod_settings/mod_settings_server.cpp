// ui/mod_settings/mod_settings_server.cpp -- the choices of the "Multiplayer: Server" section's combos and the line at its head. See
// mod_settings_server.h.

#include "mod_settings_server.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

#include <algorithm>
#include <cstdio>

namespace ui::mod_settings::detail::server {
namespace {

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

std::string Token(double value) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.9g", value);
    return buf;
}

// A distance in centimetres as the metres a player reads: "48 m", "0.5 m".
std::wstring MetresLabel(double cm) {
    char text[64];
    l10n::Fmt(text, sizeof(text), l10n::T("%s m"), Token(cm / 100.0).c_str());
    return Wide(text);
}

}  // namespace

void OptionsPlayerLimit(std::vector<Option>& out) {
    for (const char* n : {"2", "4", "8", "16"}) out.push_back({n, Wide(n)});
}

void OptionsSleep(std::vector<Option>& out) {
    out.push_back({"host", Wide(l10n::T("Only the host sleeping"))});
    out.push_back({"everyone", Wide(l10n::T("Everyone asleep"))});
    out.push_back({"never", Wide(l10n::T("Never"))});
}

void OptionsRange(std::vector<Option>& out) {
    std::vector<double> cm = {1000.0, 2500.0, 4800.0, 10000.0, 20000.0};
    const double now = static_cast<double>(CF::ResolveFloat(CR::rows::voice_distance_cm));
    if (now > 0.0 && std::find(cm.begin(), cm.end(), now) == cm.end()) cm.insert(std::upper_bound(cm.begin(), cm.end(), now), now);
    for (const double v : cm) out.push_back({Token(v), MetresLabel(v)});
    out.push_back({"0", Wide(l10n::T("Unlimited"))});
}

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
