// ui/pause_players/pause_players_page.cpp -- the Players page's widget tree. See ui/pause_players/pause_players.h.
//
// A user widget whose overlay holds two things: the list panel's column (a framed 600 x 700 box over Back's band, centred on
// the screen) and the details column, a 600 x 700 box that sits at the panel's right edge. The donors are the browser's: the
// fill and Back from ui_saveSlots_C, the scroll bar and the frame from ui_settings_C.

#include "ui/pause_players/pause_players.h"

#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ui/native_screen_footer.h"
#include "ui/pause_players/pause_players_page.h"
#include "ui/pause_players/pause_players_pool.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

namespace ui::pause_players::detail {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace E  = ue_wrap::engine;
namespace WC = ue_wrap::widget_click;

// The save window's 600 x 700 at 1080p; the details column has the same size and shares the panel's top.
constexpr float kPanelW = 600.f;
constexpr float kPanelH = 700.f;
constexpr float kRingPx = 2.f;

// The details sit in a row of three over the whole screen: a fill gap, a hidden 600 x 700 spacer exactly where the centred panel
// is, and a fill cell holding the details box at its left edge. The two fills have equal weight, so the spacer is centred and the
// box starts at the panel's right edge at any screen width. (A left pad of 1200 on a centred overlay child did the same only on
// a screen 1920 wide: on a narrower one the pad took the child's room and left it 143 wide, off the panel's side.) The 64 bottom
// pad lifts the 700 high row to the panel's top, since the panel's column is 764 high with Back's band under it and is
// centred as a whole.
constexpr float kRowPadBottom = NS::kFooterBandH;
constexpr uint8_t kSelfHitTestInvisible = 4;   // the row and its spacers take no mouse of the panel below
constexpr uint8_t kHitTestInvisible = 3;

// Every module forgets what it built (each is idempotent): a failed build leaves nothing, and a dead menu takes the page whole.
void ForgetModules() {
    ForgetDetails();
    ForgetStatus();
    ForgetBand();
    pool::Forget();
}

void* Center(void* overlay, void* child) {
    void* const slot = U::AddChild(overlay, child);
    if (slot) U::SetSlotAlign(slot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kCenter);
    return slot;
}

}  // namespace

bool BuildPage(void* menu, void* switcher, const PageHandlers& handlers, Page& out) {
    out = Page{};
    // The frame and card donors belong to a menu instance: the ones another screen resolved in another menu are dropped, and
    // the ones set here are dropped with this page.
    NS::ForgetBorderDonor();
    NS::ForgetCardBodyDonor();
    void* const saveSlots = NS::SwitcherChild(switcher, L"ui_saveSlots_C");
    void* const settings = NS::SwitcherChild(switcher, L"ui_settings_C");
    void* const fillDonor = NS::DonorField(saveSlots, L"Image_0");
    void* const barDonor = NS::DonorField(settings, L"scrollboxRoot");
    void* const backDonor = NS::DonorField(saveSlots, L"button_back");
    if (!fillDonor || !barDonor || !backDonor) {
        UE_LOGE("pause_players: a donor of the page is absent (ui_saveSlots_C.Image_0=%p ui_settings_C.scrollboxRoot=%p "
                "ui_saveSlots_C.button_back=%p) -- the page is not built", fillDonor, barDonor, backDonor);
        return false;
    }
    // The frame is cosmetic: without it the boxes fall back to a flat border.
    if (void* border = NS::DonorChild(settings, L"image_border")) NS::SetBorderDonor(border);
    else UE_LOGW("pause_players: frame donor ui_settings.image_border not found -- the page gets the flat border");
    NS::SetCardBodyDonor(backDonor);

    void* const root = NS::Spawn(P::name::UserWidgetClass, switcher);
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const ovl = tree ? NS::Spawn(L"Overlay", tree) : nullptr;
    if (!ovl) {
        UE_LOGE("pause_players: the page's root did not spawn");
        return false;
    }
    // The two back-pointers UMG writes for a cooked widget; without them the tree renders nothing.
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = ovl;

    void* const leftCol = NS::Spawn(L"VerticalBox", ovl);
    void* const panelBox = leftCol ? NS::Spawn(L"SizeBox", leftCol) : nullptr;
    void* const panelOvl = panelBox ? NS::AddFramedBox(panelBox, NS::Panel(), kRingPx) : nullptr;
    void* const column = panelOvl ? NS::Spawn(L"VerticalBox", panelOvl) : nullptr;
    if (!column) {
        UE_LOGE("pause_players: the list panel did not spawn");
        return false;
    }
    Center(ovl, leftCol);
    U::SetSizeBoxWidth(panelBox, kPanelW);
    U::SetSizeBoxHeight(panelBox, kPanelH);
    if (void* s = U::AddChild(panelOvl, column)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx,
                           NS::kNativeRingPx);
    }
    U::SetContent(panelBox, panelOvl);
    NS::AddVFill(leftCol, panelBox, 0.f, NS::kFill, NS::kTop);

    if (!pool::Build(column, barDonor)) {
        UE_LOGE("pause_players: the list did not build");
        return false;
    }
    // Under the list: the band, the status lines, the reply line.
    if (!BuildBand(column, backDonor) || !BuildStatus(column, backDonor) || !BuildReplyLine(column)) {
        UE_LOGE("pause_players: the band or the status lines did not build");
        ForgetModules();
        return false;
    }

    // Back, under the panel's left edge, in the footer's band, with World rules and Custom content after it.
    void* const backBand = NS::Spawn(L"SizeBox", leftCol);
    void* const backRow = backBand ? NS::Spawn(L"HorizontalBox", backBand) : nullptr;
    void* const back = backRow ? NS::BuildFooterBack(backRow, backDonor,
                                                     coop::text::FromUtf8Lossy(l10n::T("Back")).c_str()) : nullptr;
    void* const rules = back ? NS::BuildFooterSecondary(backRow, backDonor,
                                                        coop::text::FromUtf8Lossy(l10n::T("World rules")).c_str()) : nullptr;
    void* const content = rules ? NS::BuildFooterSecondary(backRow, backDonor,
                                                           coop::text::FromUtf8Lossy(l10n::T("Custom content")).c_str()) : nullptr;
    if (!content) {
        UE_LOGE("pause_players: Back, World rules and Custom content did not build");
        ForgetModules();
        return false;
    }
    // The tooltip's FText is kept on purpose (ue_wrap/core/ftext_utils.cpp), one per built page.
    if (!E::SetWidgetToolTip(content, coop::text::FromUtf8Lossy(
                                          l10n::T("Opens the list of what this game offers, so you can choose again.")).c_str()))
        UE_LOGW("pause_players: the Custom content button's tooltip did not set");
    U::SetSizeBoxHeight(backBand, NS::kFooterBandH);
    U::SetContent(backBand, backRow);
    NS::AddVFill(leftCol, backBand, 0.f, NS::kFill, NS::kTop);

    // The details column: a framed box, collapsed until a pick, at the panel's right edge.
    void* const detailsRow = NS::Spawn(L"HorizontalBox", ovl);
    void* const gap = detailsRow ? NS::Spawn(L"SizeBox", detailsRow) : nullptr;
    void* const mid = detailsRow ? NS::Spawn(L"SizeBox", detailsRow) : nullptr;
    void* const detailsBox = detailsRow ? NS::Spawn(L"SizeBox", detailsRow) : nullptr;
    void* const detailsOvl = detailsBox ? NS::AddFramedBox(detailsBox, NS::Panel(), kRingPx) : nullptr;
    void* const detailsCol = detailsOvl ? NS::Spawn(L"VerticalBox", detailsOvl) : nullptr;
    if (!detailsCol || !gap || !mid) {
        UE_LOGE("pause_players: the details column did not spawn");
        ForgetModules();
        return false;
    }
    if (void* s = U::AddChild(ovl, detailsRow)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 0.f, 0.f, 0.f, kRowPadBottom);
    }
    NS::AddHFill(detailsRow, gap, 1.f, NS::kFill, NS::kFill);
    U::SetSizeBoxWidth(mid, kPanelW);
    U::SetSizeBoxHeight(mid, kPanelH);
    NS::AddHFill(detailsRow, mid, 0.f, NS::kFill, NS::kFill);
    NS::AddHFill(detailsRow, detailsBox, 1.f, NS::kLeft, NS::kTop);
    E::SetWidgetVisibility(detailsRow, kSelfHitTestInvisible);
    E::SetWidgetVisibility(gap, kHitTestInvisible);
    E::SetWidgetVisibility(mid, kHitTestInvisible);
    U::SetSizeBoxWidth(detailsBox, kPanelW);
    U::SetSizeBoxHeight(detailsBox, kPanelH);
    if (void* s = U::AddChild(detailsOvl, detailsCol)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx,
                           NS::kNativeRingPx);
    }
    U::SetContent(detailsBox, detailsOvl);
    if (!BuildDetails(menu, detailsBox, detailsCol)) {
        ForgetModules();
        return false;
    }
    E::SetWidgetVisibility(detailsBox, 1);

    pool::Handlers ph;
    ph.clicked = handlers.cardClicked;
    ph.hovered = handlers.cardHovered;
    ph.unhovered = handlers.cardUnhovered;
    ph.scrolled = handlers.scrolled;
    if (!pool::BindEvents(ph) || !WC::BindClicked(back, handlers.back) || !WC::BindClicked(rules, handlers.rules) ||
        !WC::BindClicked(content, handlers.content)) {
        UE_LOGE("pause_players: an event of the page could not be bound -- the page is not built");
        WC::Unbind(back);
        WC::Unbind(rules);
        WC::Unbind(content);
        ForgetModules();
        return false;
    }
    out.root = root;
    out.column = column;
    out.backButton = back;
    out.rulesButton = rules;
    out.contentButton = content;
    out.details = detailsBox;
    out.detailsColumn = detailsCol;
    return true;
}

void ForgetPage(const Page& page) {
    if (page.backButton) WC::Unbind(page.backButton);
    if (page.rulesButton) WC::Unbind(page.rulesButton);
    if (page.contentButton) WC::Unbind(page.contentButton);
    ForgetModules();
    NS::ForgetBorderDonor();
    NS::ForgetCardBodyDonor();
}

}  // namespace ui::pause_players::detail
