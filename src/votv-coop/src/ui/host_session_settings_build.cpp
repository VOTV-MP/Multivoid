// ui/host_session_settings_build.cpp -- the session window's widget tree: the dialogs' frame (ui/native_window_frame) with the save
// and the player limit named under its title, the three answers as settings rows, the status box and the hanging buttons. The
// window's logic (its clicks, its host action and its showing) is host_session_settings.cpp; the handles the two share are
// host_session_settings_state.h.

#include "host_session_settings_state.h"

#include "ui/native_screen_rows.h"
#include "ui/native_window_frame.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/turn_on_drill.h"   // the drill's red: the status box held at one height

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/save_slots_screen.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdlib>

namespace ui::host_session_settings::detail {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NR = ui::native_screen_rows;
namespace WF = ui::native_window_frame;
namespace SSS = ue_wrap::save_slots_screen;

namespace {

// Right of the "(?)" before the control it heads.
constexpr float kMarkRightPx = 8.f;

// The "(?)" heading a row's control. A mark that did not spawn leaves its row with no help, and says so.
void HeadMark(void* controls, const char* help, const char* row) {
    void* const mark = WF::AddHelpMark(controls, help);
    if (mark) NS::SetSlotPadding(NS::SlotOf(mark), P::off::UHorizontalBoxSlot_Padding, WF::kMarkGapPx, 0.f, kMarkRightPx, 0.f);
    else UE_LOGW("host_session_settings: the \"(?)\" of %s did not spawn -- the row has no help", row);
}

// A black framed box in `col` holding one wrapping text, at least kStatusH high (kStatusOpenPortH for an Open port
// game, whose text has a line of its own about the port): the status line. Returns the text block.
void* BuildStatusBox(void* col) {
    void* const sizer = NS::Spawn(L"SizeBox", col);
    void* const frame = sizer ? NS::AddFramedBox(sizer, NS::Black(), 2.f) : nullptr;
    void* const inner = frame ? NS::Spawn(L"VerticalBox", frame) : nullptr;
    if (!inner) return nullptr;
    if (coop::dev::turn_on_drill::FixedStatusBox()) U::SetSizeBoxHeight(sizer, kStatusH);
    else if (!U::SetSizeBoxMinHeight(sizer, g_direct ? kStatusOpenPortH : kStatusH)) UE_LOGW("host_session_settings: the status box took no least height");
    U::SetContent(sizer, frame);
    if (void* s = U::AddChild(frame, inner)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    NS::SetSlotPadding(NS::AddVFill(col, sizer, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, WF::kEndPx);
    void* const text = NS::AddText(inner, L"", 16, NS::Text(), NS::kJustLeft, 0.f);
    if (text) U::SetAutoWrapText(text, true);
    return text;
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

    // Which save this is about, and how many it takes, quiet: the screen that named it is behind the window. The limit is
    // changed in Settings, and only shown here.
    char save[400];
    const std::string limit = coop::config::ResolveEnum(::coop::config_registry::rows::net_max_players);
    l10n::Fmt(save, sizeof(save), l10n::T("Save: %1$s. Up to %2$d players, you included."),
              coop::text::ToUtf8(SSS::SelectedSlot(SSS::MainMenuScreen())).c_str(), std::atoi(limit.c_str()));
    const ue_wrap::FLinearColor quiet = NS::Srgb(0xA0, 0xA0, 0xA0);
    g_saveLine = WF::AddTextLine(col, save, quiet, WF::kBodyMarginPx, WF::kCheckGapPx);
    if (!g_saveLine) UE_LOGW("host_session_settings: the line naming the save did not spawn");

    // ---- the three answers, as the game's settings rows ----
    void* section = NR::BuildSection(col, nullptr);
    NR::Row name, password, listed;
    if (!section || !NR::BuildRow(section, Wide(l10n::T("Session name")).c_str(), name) ||
        !NR::BuildRow(section, Wide(l10n::T("Password")).c_str(), password) ||
        !NR::BuildRow(section, Wide(l10n::T("Show in the server browser")).c_str(), listed)) {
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
                     "to work, your game still registers your address, the game's name and version, and how many are playing (not "
                     "who) with the server list. With Online services off nothing registers, and there is no code."),
             "Show in the server browser");
    g_listedBtn = NR::BuildCheckButton(listed, &g_listedImage);
    if (!g_pwField || !g_listedBtn) { ReleaseScreen(); return nullptr; }

    // ---- the status line ----
    g_status = BuildStatusBox(col);
    if (!g_status) { ReleaseScreen(); return nullptr; }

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
