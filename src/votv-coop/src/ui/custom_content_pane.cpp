// ui/custom_content_pane.cpp -- see ui/custom_content_pane.h.

#include "ui/custom_content_pane.h"

#include "l10n/l10n.h"

#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/f1_search.h"

#include "imgui.h"

namespace ui::custom_content_pane {
namespace {

const ui::f1_search::Entry kSearch[] = {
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
