// ui/host_session_settings_build.cpp -- the session window's widget tree: the dialogs' frame (ui/native_window_frame) with the five
// answers as settings rows, the status box and the two hanging buttons. The window's logic (its clicks, its host action and its
// showing) is host_session_settings.cpp; the handles the two share are host_session_settings_state.h.

#include "host_session_settings_state.h"

#include "ui/native_screen_rows.h"
#include "ui/native_window_frame.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::host_session_settings::detail {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NR = ui::native_screen_rows;
namespace WF = ui::native_window_frame;

namespace {

// Right of the "(?)" before the check it heads.
constexpr float kMarkRightPx = 8.f;

// A black framed box of fixed height in `col` holding one wrapping line of text: the status line. Returns the text block.
void* BuildStatusBox(void* col) {
    void* const sizer = NS::Spawn(L"SizeBox", col);
    void* const frame = sizer ? NS::AddFramedBox(sizer, NS::Black(), 2.f) : nullptr;
    void* const inner = frame ? NS::Spawn(L"VerticalBox", frame) : nullptr;
    if (!inner) return nullptr;
    U::SetSizeBoxHeight(sizer, kStatusH);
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

    // ---- the five answers, as the game's settings rows ----
    void* section = NR::BuildSection(col, nullptr);
    NR::Row name, who, password, listed, hosting;
    if (!section || !NR::BuildRow(section, Wide(l10n::T("Session name")).c_str(), name) ||
        !NR::BuildRow(section, Wide(l10n::T("Who may join")).c_str(), who) ||
        !NR::BuildRow(section, Wide(l10n::T("Password")).c_str(), password) ||
        !NR::BuildRow(section, Wide(l10n::T("Show in the server browser")).c_str(), listed) ||
        !NR::BuildRow(section, Wide(l10n::T("Hosted with")).c_str(), hosting)) {
        ReleaseScreen();
        return nullptr;
    }

    g_nameField = TF::Create(name.controls, Wide(l10n::Tc("field hint", "server name")).c_str(), kNameMaxBytes, kFieldW);
    if (!g_nameField) { ReleaseScreen(); return nullptr; }
    g_whoBtn = NR::BuildValueButton(who, L"");
    // 64, matching the join prompt: the authoring side must not truncate what the joining side accepts. An empty box says
    // "(none)" in grey: the foreground is what the hint is drawn from.
    const ue_wrap::FLinearColor quiet = NS::Srgb(0xA0, 0xA0, 0xA0);
    g_pwField = TF::Create(password.controls, Wide(l10n::Tc("field hint", "(none)")).c_str(), 64, kFieldW, false, &quiet);
    void* const mark = WF::AddHelpMark(listed.controls,
                                       l10n::T("Off: your game is not listed, but it still registers your address, the game's name and "
                                               "version, and how many are playing (no player names) with the server list, so friends with "
                                               "your code can join. Online services off: nothing registers."));
    if (mark) NS::SetSlotPadding(NS::SlotOf(mark), P::off::UHorizontalBoxSlot_Padding, WF::kMarkGapPx, 0.f, kMarkRightPx, 0.f);
    else UE_LOGW("host_session_settings: the \"(?)\" of Show in the server browser did not spawn -- the row has no help");
    g_listedBtn = NR::BuildCheckButton(listed, &g_listedImage);
    g_hostingBtn = NR::BuildValueButton(hosting, L"");
    if (!g_pwField || !g_whoBtn || !g_listedBtn || !g_hostingBtn) { ReleaseScreen(); return nullptr; }

    // ---- the status line ----
    g_status = BuildStatusBox(col);
    if (!g_status) { ReleaseScreen(); return nullptr; }

    // The two hanging buttons: Back at the left, Host the primary at the right.
    g_backBtn = WF::AddButton(frame, l10n::T("Back"), WF::kButtonGapPx);
    g_hostBtn = g_backBtn ? WF::AddButton(frame, l10n::Tc("button", "Host"), 0.f) : nullptr;
    if (!g_backBtn || !g_hostBtn || !BindEvents()) { ReleaseScreen(); return nullptr; }

    UE_LOGI("host_session_settings: screen built (root=%p)", frame.root);
    return frame.root;
}

}  // namespace ui::host_session_settings::detail
