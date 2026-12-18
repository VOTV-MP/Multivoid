// ui/host_session_settings_build.cpp -- the second hosting window's widget tree: the shell, the
// recap and name field, the two questions, the password block and the footer. The window's logic
// (its clicks, hover, host action and the switcher page) is host_session_settings.cpp; the handles
// the two share are host_session_settings_state.h.

#include "host_session_settings_state.h"

#include "ui/host_session_choices.h"   // HC::Build, the two questions

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

namespace ui::host_session_settings::detail {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;

// The selectable rows live in ui/host_session_choices, one body for the two questions here; the
// hosting window builds its connection rows from its own kit. A row's hit target is a flat UButton
// (its background tint alpha 0), which is what gives the row its click and hover events.

// A titled framed section, server_browser_panels::SectionBody's shape; local because this is the
// second caller, and the kit takes no shared framework before three.
namespace {

void* SectionBody(void* parent, const wchar_t* title) {
    void* box = NS::AddFramedBox(parent, kPanel, kBorderPx);
    void* col = box ? NS::Spawn(L"VerticalBox", box) : nullptr;
    if (!box || !col) return nullptr;
    if (void* s = U::AddChild(box, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign,
                        NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 10.f, 8.f, 10.f, 8.f);
    }
    if (title) NS::AddText(col, title, 18, kAccent, NS::kJustLeft, 0.f);
    NS::AddVFill(parent, box, 0.f, NS::kFill, NS::kTop);
    return col;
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
    if (!NS::BuildWindowShell(switcher, kWindowW, kWindowH,
                              Wide(l10n::T("Multivoid  -  Session settings")).c_str(), shell))
        return false;
    void* col = shell.column;
    g_scrim   = shell.scrim;

    // ---- what step one decided ----
    // The name is editable here (a label on the lobby); the world and the connection mode are not
    // (their consequences reach past this window, so changing them means Back). The autofill stays.
    if (void* recap = SectionBody(col, Wide(l10n::T("Your session:")).c_str())) {
        // In a row of its own so kFieldW applies (a VerticalBox slot would stretch the field; see
        // the password row).
        void* nameRow = NS::Spawn(L"HorizontalBox", recap);
        if (!nameRow) return false;
        NS::AddVFill(recap, nameRow, 0.f, NS::kFill, NS::kTop);
        g_nameField = TF::Create(nameRow, Wide(l10n::Tc("field hint", "server name")).c_str(),
                                 kNameMaxBytes, kFieldW);
        if (!g_nameField) return false;
        g_recapWorld = NS::AddText(recap, L"", 16, kDim, NS::kJustLeft, 0.f);
        g_recapConn  = NS::AddText(recap, L"", 16, kDim, NS::kJustLeft, 0.f);
        g_recapMaster = NS::AddText(recap, L"", 16, kDim, NS::kJustLeft, 0.f);
        U::SetClipping(g_recapWorld, 1);
        U::SetClipping(g_recapConn, 1);
        U::SetClipping(g_recapMaster, 1);
    }

    if (!HC::Build(col, L10N_MARK("WHO MAY JOIN"), kWho, g_who)) { ReleaseScreen(); return false; }

    // ---- the password block, collapsed until the lock goes on ----
    // One container, so the block appears and disappears whole; the field must not be ticked off
    // screen either, since its hit test is by geometry and a collapsed widget keeps its last rect.
    g_pwBlock = NS::Spawn(L"VerticalBox", col);
    if (!g_pwBlock) { ReleaseScreen(); return false; }
    NS::AddVFill(col, g_pwBlock, 0.f, NS::kFill, NS::kTop);
    NS::AddText(g_pwBlock, Wide(l10n::T("Password")).c_str(), 16, kAccent, NS::kJustLeft, 0.f);
    // In a row of its own so kFieldW applies: the field is a SizeBox with a width override, a
    // VerticalBox slot fills horizontally (968 px), and a HorizontalBox slot is auto-sized, which
    // lets the override win.
    void* pwRow = NS::Spawn(L"HorizontalBox", g_pwBlock);
    if (!pwRow) { ReleaseScreen(); return false; }
    NS::AddVFill(g_pwBlock, pwRow, 0.f, NS::kFill, NS::kTop);
    // 64, matching the join prompt: the authoring side must not truncate what the joining side
    // accepts.
    g_pwField = TF::Create(pwRow, Wide(l10n::Tc("field hint", "password")).c_str(), 64, kFieldW);
    if (!g_pwField) { ReleaseScreen(); return false; }
    g_pwHint = NS::AddText(g_pwBlock, L"", 15, kDim, NS::kJustLeft, 0.f);
    if (g_pwHint) U::SetAutoWrapText(g_pwHint, true);
    E::SetWidgetVisibility(g_pwBlock, 1);   // Collapsed: the lock starts off

    // ---- who may find it ----
    // Always present, never collapsed: its rows carry the truth for every mode (kVis) and the hint
    // explains the mode where the choice is not the host's. The field is released on this return
    // too: OnMenuTick retries the build once a second forever after the backoff.
    if (!HC::Build(col, L10N_MARK("SERVER LIST"), kVis, g_vis)) {
        ReleaseScreen(); return false;
    }
    g_visHint = NS::AddText(col, L"", 15, kDim, NS::kJustLeft, 0.f);
    if (g_visHint) U::SetAutoWrapText(g_visHint, true);

    // A Spacer with all the slack, so the footer sits at the bottom of the window; a Fill slot on
    // the footer would make its height the window's leftover, the arithmetic that pushes buttons
    // off the frame.
    if (void* spacer = NS::Spawn(L"Spacer", col)) NS::AddVFill(col, spacer, 1.f, NS::kFill, NS::kFill);

    // Footer: Back at the left, Host at the right, status between (docs/votv-ui-style.md). No
    // bordered strip: the game frames content, never a row of buttons.
    if (void* footRow = NS::Spawn(L"HorizontalBox", col)) {
        g_backBtn = NS::BuildButton(footRow, backDonor, Wide(l10n::T("Back")).c_str(), NS::kFooterBtnPx);
        g_status  = NS::AddText(footRow, L"", 16, kText, NS::kJustCenter, 1.f);
        g_hostBtn = NS::BuildButton(footRow, backDonor, Wide(l10n::Tc("button", "Host")).c_str(),
                                    NS::kFooterBtnPx);
        // Release on this path too: a false return leaves g_root null, the next tick rebuilds, and
        // TF::Create would mint a second Field with the first stranded in the module's live list.
        if (!g_backBtn || !g_hostBtn || !BindEvents()) { ReleaseScreen(); return false; }
        NS::SetHSlot(NS::SlotOf(g_backBtn), 0.f, NS::kLeft,  NS::kCenter);
        NS::SetHSlot(NS::SlotOf(g_hostBtn), 0.f, NS::kRight, NS::kCenter);
        if (void* s = NS::AddVFill(col, footRow, 0.f, NS::kFill, NS::kBottom))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, kPadPx, 0.f, 0.f);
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
