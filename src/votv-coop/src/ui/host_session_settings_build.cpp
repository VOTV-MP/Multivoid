// ui/host_session_settings_build.cpp -- the session window's widget tree: the shell, the Session section of five rows, the status
// box and the footer. The window's logic (its clicks, its host action and the switcher page) is host_session_settings.cpp; the
// handles the two share are host_session_settings_state.h.

#include "host_session_settings_state.h"

#include "ui/native_screen_footer.h"
#include "ui/native_screen_rows.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::host_session_settings::detail {

namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NR = ui::native_screen_rows;

namespace {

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
    NS::AddVFill(col, sizer, 0.f, NS::kFill, NS::kTop);
    void* const text = NS::AddText(inner, L"", 16, NS::Text(), NS::kJustLeft, 0.f);
    if (text) U::SetAutoWrapText(text, true);
    return text;
}

}  // namespace

bool BuildScreen(void* switcher) {
    void* saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
    void* backDonor = NS::DonorField(saveSlots, L"button_back");
    if (!backDonor) {
        // Fail closed and retry; the browser owns the loud alarm for a missing donor, and a second
        // dialog would only stack.
        if (++g_buildAttempts == 15) {
            g_toldTheUser = true;
            UE_LOGE("host_session_settings: ui_saveSlots_C.button_back absent after %d "
                    "attempts -- NOT building", g_buildAttempts);
        }
        return false;
    }

    NS::WindowShell shell;
    if (!NS::BuildWindowShell(switcher, kWindowW, kWindowH, Wide(l10n::T("Host this game")).c_str(), shell))
        return false;
    void* col = shell.column;
    g_scrim   = shell.scrim;

    // ---- the Session section: the five answers, as the game's settings rows ----
    void* section = NR::BuildSection(col, Wide(l10n::T("Session")).c_str());
    NR::Row name, who, password, listed, hosting;
    if (!section || !NR::BuildRow(section, Wide(l10n::T("Session name")).c_str(), name) ||
        !NR::BuildRow(section, Wide(l10n::T("Who may join")).c_str(), who) ||
        !NR::BuildRow(section, Wide(l10n::T("Password")).c_str(), password) ||
        !NR::BuildRow(section, Wide(l10n::T("Show in the server browser")).c_str(), listed) ||
        !NR::BuildRow(section, Wide(l10n::T("Hosted with")).c_str(), hosting))
        return false;

    g_nameField = TF::Create(name.controls, Wide(l10n::Tc("field hint", "server name")).c_str(), kNameMaxBytes, kFieldW);
    if (!g_nameField) return false;
    g_whoBtn = NR::BuildValueButton(who, backDonor, L"");
    // 64, matching the join prompt: the authoring side must not truncate what the joining side accepts.
    g_pwField = TF::Create(password.controls, Wide(l10n::Tc("field hint", "password")).c_str(), 64, kFieldW);
    g_listedBtn = NR::BuildCheckButton(listed, &g_listedImage);
    g_hostingBtn = NR::BuildValueButton(hosting, backDonor, L"");
    if (!g_pwField || !g_whoBtn || !g_listedBtn || !g_hostingBtn) { ReleaseScreen(); return false; }

    // ---- the status line ----
    g_status = BuildStatusBox(col);
    if (!g_status) { ReleaseScreen(); return false; }

    // A Spacer with all the slack, so the footer sits at the bottom of the window; a Fill slot on the footer would make its height
    // the window's leftover, the arithmetic that pushes buttons off the frame.
    if (void* spacer = NS::Spawn(L"Spacer", col)) NS::AddVFill(col, spacer, 1.f, NS::kFill, NS::kFill);

    // Footer: the one footer of our windows (docs/votv-ui-style.md): Back at the left, Host the primary at the right. The status
    // slot between them stays empty: this window's status line is the box above.
    if (void* footRow = NS::Spawn(L"HorizontalBox", col)) {
        g_backBtn = NS::BuildFooterBack(footRow, backDonor, Wide(l10n::T("Back")).c_str());
        g_hostBtn = g_backBtn && NS::BuildFooterStatus(footRow)
                        ? NS::BuildFooterPrimary(footRow, backDonor, Wide(l10n::Tc("button", "Host")).c_str()) : nullptr;
        // Release on this path too: a false return leaves g_root null, the next tick rebuilds, and
        // TF::Create would mint a second Field with the first stranded in the module's live list.
        if (!g_backBtn || !g_hostBtn || !BindEvents()) { ReleaseScreen(); return false; }
        NS::AddVFill(col, footRow, 0.f, NS::kFill, NS::kBottom);
    } else {
        ReleaseScreen();
        return false;
    }

    g_root = shell.root;
    g_box  = shell.box;   // the FRAME, for the fit probe -- root is full-screen

    // Attach at birth, not at first Show(): an unattached widget tree is GC food (it renders until
    // the next collection, then AddChild on the dead object returns null). Not AddToRoot: a
    // switcher child is reachable from the menu, the reference wanted.
    void* slot = U::AddChild(switcher, g_root);
    g_page.SetOurIndex(U::IndexOfChild(switcher, g_root));
    if (g_page.OurIndex() < 0) {
        UE_LOGE("host_session_settings: built the session window but could NOT place it in "
                "the menu switcher (AddChild slot=%p, GetChildIndex=-1) -- it cannot be shown "
                "this menu", slot);
        // Release, not Destroy: the tree just built is orphaned, so RemoveChild into it is a call
        // against whatever reuses the slot; clearing g_root alone would leak the heap Field on
        // every rebuild.
        ReleaseScreen();
        g_root = nullptr;
        return false;
    }
    UE_LOGI("host_session_settings: screen built (root=%p index=%d) after %d attempt(s)",
            g_root, g_page.OurIndex(), g_buildAttempts + 1);
    return true;
}

}  // namespace ui::host_session_settings::detail
