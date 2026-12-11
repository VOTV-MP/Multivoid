// ui/chat_pane.cpp -- see ui/chat_pane.h.

#include "ui/chat_pane.h"

#include "l10n/l10n.h"

#include "coop/comms/peer_action_feed.h"
#include "coop/config/config.h"
#include "ui/f1_search.h"

#include "imgui.h"

namespace ui::chat_pane {
namespace {

const ui::f1_search::Entry kSearch[] = {
    {"Interface", "Chat", "peer_action_notifications", L10N_MARK("Peer action notifications"),
     L10N_MARK("Show a chat line when another player does a shared action (e.g. deletes an email). Local preference; "
               "persists across sessions."),
     "chat line message notification feed hide stop spam email deleted"},
    {"Interface", "Chat", "skin_change_messages", L10N_MARK("Skin change messages"),
     L10N_MARK("Show a chat line when another player changes their skin. Local preference; the host can also turn "
               "these off for everyone."),
     "chat line message outfit swap changes look hide stop spam"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

}  // namespace

// Peer action notifications: show a chat/feed line when another player does a shared
// action everyone should see (first: deleting an email). A LOCAL view preference
// (each peer decides whether IT sees these lines), persisted (multivoid.ini
// ui.chat.peer_actions); the checkbox sets the row and peer_action_feed follows it.
// Rendered locally from the existing wire event -- no extra traffic; see
// coop::peer_action_feed.
void Render() {
    bool on = coop::peer_action_feed::Enabled();
    if (ImGui::Checkbox(l10n::Label(l10n::T("Peer action notifications"), "peer_action_notifications"), &on))
        coop::config::SetValue(::coop::config_registry::rows::ui_chat_peer_actions,
                               on ? "1" : "0");
    ui::f1_search::Anchor("peer_action_notifications");
    ImGui::TextDisabled("%s", l10n::T("Show a chat line when another player does a shared action (e.g. deletes an "
                                      "email). Local preference; persists across sessions."));
    bool skins = coop::config::ResolveFlag(::coop::config_registry::rows::ui_chat_skin_changes);
    if (ImGui::Checkbox(l10n::Label(l10n::T("Skin change messages"), "skin_change_messages"), &skins))
        coop::config::SetValue(::coop::config_registry::rows::ui_chat_skin_changes, skins ? "1" : "0");
    ui::f1_search::Anchor("skin_change_messages");
    ImGui::TextDisabled("%s", l10n::T("Show a chat line when another player changes their skin. Local preference; the "
                                      "host can also turn these off for everyone."));
}

}  // namespace ui::chat_pane
