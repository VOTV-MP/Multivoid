// ui/text_size_pane.cpp -- see ui/text_size_pane.h.

#include "ui/text_size_pane.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "ui/f1_search.h"
#include "ui/fonts.h"
#include "ui/help_marker.h"
#include "ui/scale.h"

#include "imgui.h"

#include <cstdio>

namespace ui::text_size_pane {
namespace {

using ui::scale::S;

const ui::f1_search::Entry kSearch[] = {
    {"Interface", "Text and size", "fonts", L10N_MARK("Overlay fonts (per surface):"),
     L10N_MARK("Each part of the menu picks its own font; the change shows at once."),
     "font typeface text style letters family pixel roboto cascadia jetbrains fixedsys chat menu nameplate"},
    {"Interface", "Text and size", "ui_size", L10N_MARK("UI size"),
     L10N_MARK("Scales the whole overlay (menus, chat, nameplates) on top of the automatic resolution scale. Applies "
               "when you release the slider."),
     "text size bigger larger tiny small zoom scale readable writing menus magnify"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

}  // namespace

// Overlay fonts -- GRANULAR per surface: chat, the net-stats widget, the nameplates
// and the menu/panels each pick their OWN family. A combo sets the ui.font.<role> row; the
// render thread applies it and rebuilds the atlas on its next frame.
void Render() {
    namespace F = ui::fonts;
    const char* famItems[F::kFamilyCount];
    for (int i = 0; i < F::kFamilyCount; ++i)
        famItems[i] = F::FamilyLabel(static_cast<F::Family>(i));
    ImGui::TextUnformatted(l10n::T("Overlay fonts (per surface):"));
    ui::f1_search::Anchor("fonts");
    for (int r = 0; r < F::kRoleCount; ++r) {
        const auto role = static_cast<F::Role>(r);
        int cur = static_cast<int>(F::RoleFamily(role));
        ImGui::PushID(r);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
        if (ImGui::Combo(l10n::Label(F::RoleLabel(role), "font_role"), &cur, famItems, F::kFamilyCount))
            coop::config::SetValue(coop::config_registry::FontRoleRow(static_cast<size_t>(r)),
                                   F::FamilyToken(static_cast<F::Family>(cur)));
        ImGui::PopID();
    }
    ImGui::TextDisabled("%s", l10n::T("Each part of the menu picks its own font; the change shows at once."));
    ImGui::TextDisabled("%s", l10n::T("Fixedsys (VOTV) is the game's terminal pixel font; JetBrains and Cascadia are "
                                      "monospace; Roboto is proportional."));

    // UI size: a multiplier on top of the resolution factor. Applied on slider
    // RELEASE, not per drag frame -- each apply re-bakes the font atlas (a
    // one-frame ~100 ms hitch).
    ImGui::Spacing();
    ImGui::SeparatorText(l10n::Label(l10n::T("UI size"), "ui_size"));
    ui::f1_search::Anchor("ui_size");
    // sPending is the handle while it is dragged; sSeen is the applied value it last mirrored. The
    // render thread applies the row on its next frame, so the slider follows the applied value.
    static float sPending = ui::scale::UserScale();
    static float sSeen = -1.f;      // never a valid scale -> the first frame syncs
    ImGui::SetNextItemWidth(S(260.f));
    ImGui::SliderFloat("##uiscale", &sPending, ui::scale::UserScaleMin(),
                       ui::scale::UserScaleMax(), "%.2fx");
    if (!ImGui::IsItemActive() && ui::scale::UserScale() != sSeen)
        sPending = sSeen = ui::scale::UserScale();
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        const auto& scaleRow = *::coop::config_registry::rows::ui_scale.row;
        if (sPending < static_cast<float>(scaleRow.lo)) sPending = static_cast<float>(scaleRow.lo);
        if (sPending > static_cast<float>(scaleRow.hi)) sPending = static_cast<float>(scaleRow.hi);
        char v[16];
        std::snprintf(v, sizeof(v), "%.2f", sPending);
        coop::config::SetValue(::coop::config_registry::rows::ui_scale, v);
    }
    ImGui::SameLine();
    ui::help_marker::HelpMarker(L10N_MARK("Scales the whole overlay (menus, chat, nameplates) on top of the automatic "
                                          "resolution scale. Applies when you release the slider."));
    ImGui::TextDisabled("%s", l10n::T("Everything scales with the screen automatically; this is your extra zoom."));
}

}  // namespace ui::text_size_pane
