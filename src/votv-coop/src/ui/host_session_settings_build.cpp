// ui/host_session_settings_build.cpp -- the session window's widget tree: the dialogs' frame (ui/native_window_frame) with the save
// named under its title, the answers as settings rows, the status box and the hanging buttons. The window's logic (its clicks,
// its host action and its showing) is host_session_settings.cpp; the handles the two share are host_session_settings_state.h.

#include "host_session_settings_state.h"

#include "ui/native_screen_rows.h"
#include "ui/native_window_frame.h"
#include "ui/profile_hint.h"

#include "coop/config/config_registry.h"
#include "coop/config/setting_words.h"
#include "coop/dev/turn_on_drill.h"   // the drill's red: the status box held at one height

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"

#include <algorithm>

namespace ui::host_session_settings::detail {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NR = ui::native_screen_rows;
namespace WF = ui::native_window_frame;
namespace SSS = ue_wrap::save_slots_screen;

namespace {

// Right of the "(?)" before the control it heads.
constexpr float kMarkRightPx = 8.f;
// Above the amber lines, between them and the text over them.
constexpr float kRulesAbovePx = 4.f;

// The "(?)" heading a row's control. A mark that did not spawn leaves its row with no help, and says so.
void HeadMark(void* controls, const char* help, const char* row) {
    void* const mark = WF::AddHelpMark(controls, help);
    if (mark) NS::SetSlotPadding(NS::SlotOf(mark), P::off::UHorizontalBoxSlot_Padding, WF::kMarkGapPx, 0.f, kMarkRightPx, 0.f);
    else UE_LOGW("host_session_settings: the \"(?)\" of %s did not spawn -- the row has no help", row);
}

// A black framed box in `col` holding the status text and under it the amber lines, both wrapping, at least kStatusH high, with
// `belowPx` under it.
// Gives both text blocks; false when one did not spawn. The amber one stands collapsed until it has something to say.
bool BuildStatusBox(void* col, float belowPx, void*& status, void*& rules) {
    void* const sizer = NS::Spawn(L"SizeBox", col);
    void* const frame = sizer ? NS::AddFramedBox(sizer, NS::Black(), 2.f) : nullptr;
    void* const inner = frame ? NS::Spawn(L"VerticalBox", frame) : nullptr;
    if (!inner) return false;
    if (coop::dev::turn_on_drill::FixedStatusBox()) U::SetSizeBoxHeight(sizer, kStatusH);
    else if (!U::SetSizeBoxMinHeight(sizer, kStatusH)) UE_LOGW("host_session_settings: the status box took no least height");
    U::SetContent(sizer, frame);
    if (void* s = U::AddChild(frame, inner)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    void* const slot = NS::AddVFill(col, sizer, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, belowPx);
    status = NS::AddText(inner, L"", 16, NS::Text(), NS::kJustLeft, 0.f);
    rules = NS::AddText(inner, L"", 16, NS::Amber(), NS::kJustLeft, 0.f);
    if (!status || !rules) return false;
    U::SetAutoWrapText(status, true);
    U::SetAutoWrapText(rules, true);
    NS::SetSlotPadding(NS::SlotOf(rules), P::off::UVerticalBoxSlot_Padding, 0.f, kRulesAbovePx, 0.f, 0.f);
    ue_wrap::engine::SetWidgetVisibility(rules, 1);
    return true;
}

// The Player limit drop-down's options: the limit row's choices, and the value in force as one more of its own when the list
// does not name it. The index of the value in force.
int LimitOptions(std::vector<std::wstring>& labels) {
    std::vector<coop::config::setting_words::Choice> choices;
    coop::config::setting_words::Choices(::coop::config_registry::rows::net_max_players.row, g_limit, choices);
    const auto named = [](const coop::config::setting_words::Choice& c) { return c.token == g_limit; };
    if (std::none_of(choices.begin(), choices.end(), named)) choices.push_back({g_limit, g_limit});
    g_limitTokens.clear();
    int picked = 0;
    for (const coop::config::setting_words::Choice& c : choices) {
        if (c.token == g_limit) picked = static_cast<int>(g_limitTokens.size());
        g_limitTokens.push_back(c.token);
        labels.push_back(Wide(c.label.c_str()));
    }
    return picked;
}

}  // namespace

void* BuildScreen() {
    WF::Spec spec;
    spec.title = l10n::T("Host this game");
    spec.width = kWindowW;
    spec.tag = "host_session_settings";
    WF::Frame frame;
    if (!WF::Build(spec, frame)) return nullptr;
    void* col = frame.column;

    // Which save this is about, quiet: the screen that named it is behind the window.
    char save[400];
    l10n::Fmt(save, sizeof(save), l10n::T("Save: %s"),
              coop::text::ToUtf8(SSS::SelectedSlot(SSS::MainMenuScreen())).c_str());
    const ue_wrap::FLinearColor quiet = NS::Srgb(0xA0, 0xA0, 0xA0);
    g_saveLine = WF::AddTextLine(col, save, quiet, WF::kBodyMarginPx, WF::kCheckGapPx);
    if (!g_saveLine) UE_LOGW("host_session_settings: the line naming the save did not spawn");

    // ---- the answers, as the game's settings rows ----
    void* section = NR::BuildSection(col, nullptr);
    NR::Row name, password, listed, limit, type;
    if (!section || !NR::BuildRow(section, Wide(l10n::T("Session name")).c_str(), name) ||
        !NR::BuildRow(section, Wide(l10n::T("Password")).c_str(), password) ||
        !NR::BuildRow(section, Wide(l10n::T("Show in the server browser")).c_str(), listed) ||
        !NR::BuildRow(section, Wide(l10n::T("Player limit")).c_str(), limit) ||
        !NR::BuildRow(section, Wide(l10n::T("Connection type")).c_str(), type)) {
        ReleaseScreen();
        return nullptr;
    }

    g_nameField = TF::Create(name.controls, Wide(l10n::Tc("field hint", "server name")).c_str(), kNameMaxBytes, kFieldW);
    if (!g_nameField) { ReleaseScreen(); return nullptr; }
    // 64, matching the join prompt: the authoring side must not truncate what the joining side accepts. An empty box says
    // "(none)" in grey: the foreground is what the hint is drawn from.
    g_pwField = TF::Create(password.controls, Wide(l10n::Tc("field hint", "(none)")).c_str(), 64, kFieldW, false, &quiet);
    HeadMark(listed.controls,
             l10n::T("On: everyone sees your game in Join a game.\n\nOff: only friends with your join code can find it. For the code "
                     "to work, your game still registers your IP, the game's name and version, and how many are playing (not "
                     "who) with the server list. With Master server and relay off nothing registers, and there is no code."),
             "Show in the server browser");
    g_listedBtn = NR::BuildCheckButton(listed, &g_listedImage);
    if (!g_pwField || !g_listedBtn) { ReleaseScreen(); return nullptr; }

    std::vector<std::wstring> limits;
    const int limitPick = LimitOptions(limits);
    g_limitCombo = NR::BuildCombo(limit, limits, limitPick, kFieldW);
    const std::vector<std::wstring> types = {Wide(l10n::T("NAT traversal / relay")), Wide(l10n::T("Port forwarding (UDP)"))};
    g_typeCombo = NR::BuildCombo(type, types, g_direct ? 1 : 0, kFieldW);
    if (!g_limitCombo || !g_typeCombo) { ReleaseScreen(); return nullptr; }

    // ---- the status box, and the line about the profile under it while the player has set nothing of it ----
    const bool hint = ui::profile_hint::Due();
    if (!BuildStatusBox(col, hint ? 0.f : WF::kEndPx, g_status, g_rules)) { ReleaseScreen(); return nullptr; }
    if (hint) {
        g_profileLine = WF::AddTextLine(col, l10n::T(ui::profile_hint::Text()), quiet, WF::kBodyMarginPx, WF::kCheckGapPx);
        if (g_profileLine)
            NS::SetSlotPadding(NS::SlotOf(g_profileLine), P::off::UVerticalBoxSlot_Padding, WF::kBodyMarginPx, WF::kCheckGapPx,
                               WF::kBodyMarginPx, WF::kEndPx);
        else
            UE_LOGW("host_session_settings: the line about the profile did not spawn");
    }

    // The hanging buttons: Turn on while it has a use, Back, Host the primary at the right. Turn on
    // stands first: when its press takes it away the row centres again, and the button that then slides under the pointer
    // is Back, never Host.
    g_turnOnBtn = WF::AddButton(frame, l10n::Tc("button", "Turn on"), WF::kButtonGapPx);
    g_backBtn = g_turnOnBtn ? WF::AddButton(frame, l10n::T("Back"), WF::kButtonGapPx) : nullptr;
    g_hostBtn = g_backBtn ? WF::AddButton(frame, l10n::Tc("button", "Host"), 0.f) : nullptr;
    if (!g_backBtn || !g_hostBtn || !BindEvents()) { ReleaseScreen(); return nullptr; }

    UE_LOGI("host_session_settings: screen built (root=%p)", frame.root);
    return frame.root;
}

}  // namespace ui::host_session_settings::detail
