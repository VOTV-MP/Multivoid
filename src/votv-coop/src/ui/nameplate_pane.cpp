// ui/nameplate_pane.cpp -- see ui/nameplate_pane.h.

#include "ui/nameplate_pane.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "ui/f1_search.h"
#include "ui/scale.h"

#include "imgui.h"

#include <cstdint>

namespace ui::nameplate_pane {
namespace {

using ui::scale::S;

const ui::f1_search::Entry kSearch[] = {
    {"Appearance", "Nameplate", "nameplate", L10N_MARK("Show my nameplate to other players"),
     L10N_MARK("Off = other players no longer see the floating name and health bar over your head, including players "
               "who join later. Remembered for next time."),
     "floating tag name tag over head overhead hide stop health bar"},
    {"Appearance", "Nameplate", "nickname_color", L10N_MARK("Nickname color"),
     L10N_MARK("Colors your nickname wherever it shows (nameplate, chat, player list) for every other player, "
               "including players who join later. Remembered for next time."),
     "name colour green bright custom paint tint nick"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

}  // namespace

// The local player's plate-visibility preference. SYNCED (a live NameplateChange plus the
// Join prefs byte for late joiners) and persisted (multivoid.ini nameplate=).
void Render() {
    bool on = coop::nameplate::LocalVisible();
    if (ImGui::Checkbox(l10n::Label(l10n::T("Show my nameplate to other players"), "show_my_nameplate_to_other_players"), &on))
        coop::config::SetValue(::coop::config_registry::rows::nameplate, on ? "1" : "0");
    ui::f1_search::Anchor("nameplate");
    ImGui::TextDisabled("%s", l10n::T("Off = other players no longer see the floating name and health bar over your "
                                      "head, including players who join later. Remembered for next time."));

    // The local player's nick COLOUR preference. SYNCED (a live NickColorChange plus the Join
    // colour field for late joiners) and persisted (multivoid.ini nick_color=). Committed on a
    // debounce after the last edit rather than per drag frame, since each commit persists and
    // announces over the wire; the debounce and its reason are at the picker below.
    ImGui::Spacing();
    ImGui::SeparatorText(l10n::Label(l10n::T("Nickname color"), "nickname_color"));
    ui::f1_search::Anchor("nickname_color");
    const uint32_t cur = coop::nick_color::LocalPacked();
    bool custom = coop::nick_color::IsCustom(cur);
    // The picker's WORKING color: re-seeded only when the live pref changes
    // underneath us (boot/ini or a commit), never per frame -- a per-frame
    // reseed would snap the swatch back mid-drag (the pref commits debounced).
    static float    sCol[3] = { 1.f, 1.f, 1.f };
    static uint32_t sSeen = 0xFFFFFFFFu;  // never a valid packed value -> first frame seeds
    static bool     sDirty = false;       // an uncommitted picker edit is pending
    static double   sLastEditAt = 0.0;
    if (!sDirty && cur != sSeen) {
        sSeen = cur;
        if (coop::nick_color::IsCustom(cur)) {
            sCol[0] = coop::nick_color::R(cur) / 255.f;
            sCol[1] = coop::nick_color::G(cur) / 255.f;
            sCol[2] = coop::nick_color::B(cur) / 255.f;
        }
    }
    const auto packWorking = [&] {
        return coop::nick_color::Pack(static_cast<uint8_t>(sCol[0] * 255.f + 0.5f),
                                      static_cast<uint8_t>(sCol[1] * 255.f + 0.5f),
                                      static_cast<uint8_t>(sCol[2] * 255.f + 0.5f));
    };
    if (ImGui::Checkbox(l10n::Label(l10n::T("Custom nickname color"), "custom_nickname_color"), &custom)) {
        sDirty = false;  // the toggle IS the commit
        coop::config::SetValue(::coop::config_registry::rows::nick_color,
                               coop::nick_color::IniTextFor(custom ? packWorking() : 0u).c_str());
    }
    if (coop::nick_color::IsCustom(coop::nick_color::LocalPacked())) {
        ImGui::SetNextItemWidth(S(220.f));
        // Commit DEBOUNCED on the picker's own value-changed signal, because
        // IsItemDeactivatedAfterEdit does not fire reliably on a composite picker and
        // the colour would only apply after re-toggling the checkbox. Every edit
        // re-arms a short timer; ~0.35 s after the last change the pref persists +
        // announces ONCE (no per-drag-frame wire spam).
        if (ImGui::ColorPicker3("##nickcolor", sCol,
                                ImGuiColorEditFlags_PickerHueWheel |
                                    ImGuiColorEditFlags_NoSidePreview |
                                    ImGuiColorEditFlags_NoAlpha)) {
            sDirty = true;
            sLastEditAt = ImGui::GetTime();
        }
        if (sDirty && ImGui::GetTime() - sLastEditAt > 0.35) {
            sDirty = false;
            const uint32_t packed = packWorking();
            sSeen = packed;  // the commit lands async (GT hop); don't re-seed meanwhile
            coop::config::SetValue(::coop::config_registry::rows::nick_color,
                                   coop::nick_color::IniTextFor(packed).c_str());
        }
    }
    ImGui::TextDisabled("%s", l10n::T("Colors your nickname wherever it shows (nameplate, chat, player list) for "
                                      "every other player, including players who join later. Remembered for next time."));
}

}  // namespace ui::nameplate_pane
