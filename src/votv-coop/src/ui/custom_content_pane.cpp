// ui/custom_content_pane.cpp -- see ui/custom_content_pane.h.

#include "ui/custom_content_pane.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/f1_search.h"
#include "ui/help_marker.h"

#include "imgui.h"

namespace ui::custom_content_pane {
namespace {

const ui::f1_search::Entry kSearch[] = {
    {"Custom content", "From servers", "custom_content_mode", L10N_MARK("Custom content"),
     L10N_MARK("Pictures and printed models a server's host made. Ask: a window on joining lists what the server "
               "offers, by kind; nothing downloads before you choose. The host sees its own content whatever this says."),
     "download pictures models 3d printed images host made server owner allow block decide files"},
    {"Custom content", "From servers", "custom_content_reopen", L10N_MARK("Custom content from this server..."),
     L10N_MARK("Available while you are in someone else's game and the setting is \"Ask me\"."),
     "window offer list reopen again pictures models"},
    {"Custom content", "From servers", "custom_content_forget", L10N_MARK("Forget remembered servers"), nullptr,
     "answers ask again reset remembered servers"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

}  // namespace

void Render() {
    namespace CP = coop::content_policy;
    struct Choice { const char* token; const char* label; const char* id; };
    // In Mode order: Ask, All, Cached, Off.
    static const Choice kChoices[] = {
        {"ask", L10N_MARK("Ask me when I join a server"), "content_mode_ask"},
        {"all", L10N_MARK("Download and show"), "content_mode_all"},
        {"cached", L10N_MARK("Show only what I already have"), "content_mode_cached"},
        {"off", L10N_MARK("Don't show custom content"), "content_mode_off"},
    };
    const CP::Mode mode = CP::CurrentMode();
    const char* shown = mode == CP::Mode::Closed ? l10n::T("The saved value cannot be read -- pick one")
                                                 : l10n::T(kChoices[static_cast<size_t>(mode)].label);
    if (ImGui::BeginCombo(l10n::Label(l10n::T("Custom content"), "custom_content_mode"), shown)) {
        for (size_t i = 0; i < sizeof(kChoices) / sizeof(kChoices[0]); ++i) {
            const bool current = mode != CP::Mode::Closed && i == static_cast<size_t>(mode);
            // Choosing the value already in force sets nothing: a set notifies every subscriber, changed or not.
            if (ImGui::Selectable(l10n::Label(l10n::T(kChoices[i].label), kChoices[i].id), current) && !current)
                coop::config::SetValue(::coop::config_registry::rows::content_custom, kChoices[i].token);
        }
        ImGui::EndCombo();
    }
    // The combo, closed: a result is clicked with the combo shut, and an open one is not what an anchor lands on.
    ui::f1_search::Anchor("custom_content_mode");
    ImGui::SameLine();
    ui::help_marker::HelpMarker(L10N_MARK("Pictures and printed models a server's host made. Ask: a window on joining "
                                          "lists what the server offers, by kind; nothing downloads before you choose. "
                                          "The host sees its own content whatever this says."));
    ImGui::Spacing();

    const bool asking = CP::Asking();
    ImGui::BeginDisabled(!asking);
    if (ImGui::Button(l10n::Label(l10n::T("Custom content from this server..."), "custom_content_reopen")))
        ue_wrap::game_thread::Post([] { CP::offer::Reopen(); });
    ImGui::EndDisabled();
    ui::f1_search::Anchor("custom_content_reopen");
    if (!asking)
        ImGui::TextDisabled("%s", l10n::T("Available while you are in someone else's game and the setting is \"Ask me\"."));
    ImGui::Spacing();

    static bool confirming = false;
    if (!confirming) {
        if (ImGui::Button(l10n::Label(l10n::T("Forget remembered servers"), "custom_content_forget"))) confirming = true;
        ui::f1_search::Anchor("custom_content_forget");
    } else {
        ImGui::TextUnformatted(l10n::T("Forget every server you answered for? You will be asked again on each."));
        if (ImGui::Button(l10n::Label(l10n::T("Yes, forget them"), "custom_content_forget_yes"))) {
            ue_wrap::game_thread::Post([] { CP::ForgetRemembered(); });
            confirming = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(l10n::Label(l10n::T("Keep them"), "custom_content_forget_no"))) confirming = false;
    }
}

}  // namespace ui::custom_content_pane
