// ui/host_tools/event_words.cpp -- see ui/host_tools/event_words.h.

#include "ui/host_tools/event_words.h"

#include "coop/input/game_key_use.h"
#include "l10n/l10n.h"
#include "ui/event_binds.h"
#include "ui/mod_keys.h"

#include <cstdio>
#include <cstring>

namespace ui::host_tools::event_words {

namespace GK = coop::input::game_key_use;

const char* EventTimeText(const char* t) {
    if (std::strcmp(t, "trigger") == 0) return l10n::T("trigger");
    if (std::strcmp(t, "rep-gated") == 0) return l10n::T("rep-gated");
    if (std::strcmp(t, "ambient") == 0) return l10n::T("ambient");
    return t;
}

std::string EventRefusalText(const event_binds::BindRefusal& r) {
    char body[320];
    if (r.ours == ui::mod_keys::Function::CloseWindow) {
        std::snprintf(body, sizeof(body), "%s", l10n::T("Alt+F4 closes the game window, so it cannot be an event key."));
    } else if (r.ours != ui::mod_keys::Function::None) {
        const char* what = "";
        switch (r.ours) {
            case ui::mod_keys::Function::Menu: what = l10n::T("the server list"); break;
            case ui::mod_keys::Function::CheatMenu: what = l10n::T("the cheat menu"); break;
            case ui::mod_keys::Function::Freecam: what = l10n::T("the free camera"); break;
            case ui::mod_keys::Function::Chat: what = l10n::T("chat"); break;
            case ui::mod_keys::Function::PushToTalk: what = l10n::T("push-to-talk"); break;
            case ui::mod_keys::Function::Radio: what = l10n::T("the radio"); break;
            case ui::mod_keys::Function::Whisper: what = l10n::T("whispering"); break;
            case ui::mod_keys::Function::MicMute: what = l10n::T("muting the microphone"); break;
            case ui::mod_keys::Function::Ping: what = l10n::T("pinging"); break;
            case ui::mod_keys::Function::Screenshot: what = l10n::T("screenshots"); break;
            default: break;
        }
        l10n::Fmt(body, sizeof(body), l10n::T("%1$s is Multivoid's own key for %2$s."), r.baseKeyText.c_str(), what);
    } else if (r.needsCtrl) {
        std::snprintf(body, sizeof(body), "%s",
                      l10n::T("This event can wreck a save, so only a Ctrl combination can be bound to it."));
    } else {
        switch (r.kind) {
            case GK::Kind::KeyUsed:
                l10n::Fmt(body, sizeof(body), l10n::T("%1$s is the game's key for \"%2$s\"."), r.keyText.c_str(),
                          r.why.actions.c_str());
                break;
            case GK::Kind::ModifierUsed:
                l10n::Fmt(body, sizeof(body),
                          l10n::T("%1$s would take the game's key %2$s (\"%3$s\") whenever you hold %4$s (\"%5$s\")."),
                          r.keyText.c_str(), r.baseKeyText.c_str(), r.why.actions.c_str(), r.why.modifier.c_str(),
                          r.why.modActions.c_str());
                break;
            case GK::Kind::Unreadable:
                std::snprintf(body, sizeof(body), "%s", l10n::T("The game's own key list could not be read."));
                break;
            default:
                return {};
        }
    }
    char line[640];
    if (r.wasSaved)
        l10n::Fmt(line, sizeof(line), l10n::T("Saved keybind for %1$s removed: %2$s"), r.eventName.c_str(), body);
    else
        l10n::Fmt(line, sizeof(line), l10n::T("Not bound to %1$s: %2$s Pick another key."), r.eventName.c_str(), body);
    return line;
}

}  // namespace ui::host_tools::event_words
