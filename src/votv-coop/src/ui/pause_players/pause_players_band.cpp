// ui/pause_players/pause_players_band.cpp -- the Players page's action buttons and its reply line. See ui/pause_players/pause_players.h.
//
// Six buttons in three rows of two cells: Teleport to them | Bring them here; Restore vitals | Send to the crematorium...
// (host only); Kick | Ban.... A hidden button leaves its cell empty and a row with both hidden collapses; with nothing picked the
// buttons this viewer could be offered show greyed (disabled). Every press is a
// command line through command_sync::Submit, aimed at the picked player's number read at the press from the model's current
// row. The UI judges nothing: the host's own check decides and its reply comes back to the reply line. Ban and the
// crematorium need two presses: the first arms the picked player's number; any other press, a pick change, the close, or the
// picked player's row going or being taken by another player drops the arm. A change of the row's ping or mic does not.

#include "ui/pause_players/pause_players.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_pool.h"
#include "ui/pause_players/pause_players_state.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <string>
#include <string_view>

namespace ui::pause_players::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;
namespace M  = ui::pause_players::model;
namespace LG = coop::session::local_grants;

using coop::permissions::grants::Projected;

enum Btn { kTp, kTphere, kRestore, kCremate, kKick, kBan, kBtnCount };
constexpr int kRows = 3;
constexpr float kBandBtnH = 36.f;

struct Cell {
    void* box = nullptr;   // the SizeBox that holds the button: collapsing it empties the cell
    void* btn = nullptr;
};

Cell  g_cell[kBtnCount];
void* g_row[kRows] = {};
void* g_reply = nullptr;
unsigned short g_armBan = 0;       // the playerNo a first Ban press armed, 0 = none
unsigned short g_armCremate = 0;
int   g_enabled[kBtnCount] = {-1, -1, -1, -1, -1, -1};   // the enabled state last written to each button; -1 = none yet
// The visibility each cell and row holds and whether the Ban and crematorium labels read as armed (-1 = none written yet), so a
// refresh that changes nothing dispatches nothing (ui/pause_players/pause_players_cache.h).
int   g_visCell[kBtnCount] = {-1, -1, -1, -1, -1, -1};
int   g_visRow[kRows] = {-1, -1, -1};
int   g_armedLabel[2] = {-1, -1};

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const char* LabelOf(Btn b, bool armed) {
    switch (b) {
    case kTp:      return l10n::T("Teleport to them");
    case kTphere:  return l10n::T("Bring them here");
    case kRestore: return l10n::T("Restore vitals");
    case kCremate: return armed ? l10n::T("Confirm crematorium") : l10n::T("Send to the crematorium...");
    case kKick:    return l10n::T("Kick");
    case kBan:     return armed ? l10n::T("Confirm ban") : l10n::T("Ban...");
    default:       return "";
    }
}

// Whether `b` is offered for the picked row: the viewer holds the bit (a bit is display only; the host judges), the row is
// not the viewer's own, on the host the target is world-ready, and the host's own row is never a Kick or Ban target.
bool Offered(Btn b, const M::Entry& e, bool hostViewer) {
    if (e.isLocal) return false;
    if (hostViewer && !e.worldReady) return false;
    switch (b) {
    case kTp:      return LG::Has(Projected::Tp);
    case kTphere:  return LG::Has(Projected::Tphere);
    case kRestore:
    case kCremate: return hostViewer;
    case kKick:    return LG::Has(Projected::Kick) && !e.isHost;
    case kBan:     return LG::Has(Projected::Ban) && !e.isHost;
    default:       return false;
    }
}

void SetLabel(Btn b, bool armed) {
    if (void* t = U::ChildAt(g_cell[b].btn, 0)) E::SetWidgetText(t, Wide(LabelOf(b, armed)).c_str());
}

bool MakeCell(void* row, void* donorBtn, Btn b, bool danger, bool second) {
    void* const cellBox = NS::Spawn(L"HorizontalBox", row);
    if (!cellBox) return false;
    void* const slot = NS::AddHFill(row, cellBox, 1.f, NS::kFill, NS::kCenter);
    if (slot && second) NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 6.f, 0.f, 0.f, 0.f);
    void* box = nullptr;
    void* const btn = NS::BuildSizedButton(cellBox, donorBtn, Wide(LabelOf(b, false)).c_str(), NS::kFooterBtnPx, 0.f,
                                           kBandBtnH, &box);
    if (!btn || !box) return false;
    NS::SetHSlot(NS::SlotOf(box), 1.f, NS::kFill, NS::kCenter);
    if (danger) {
        // A flat dark red body with red text: the chrome tinted by its background colour, the label in the destructive red.
        const ue_wrap::FLinearColor body = NS::Srgb(0xA0, 0x00, 0x00);
        U::CallOneValue(btn, L"Button", L"SetBackgroundColor", &body, sizeof(body));
        if (void* t = U::ChildAt(btn, 0)) E::SetTextBlockColorDispatch(t, NS::Bad());
    }
    g_cell[b].box = box;
    g_cell[b].btn = btn;
    return true;
}

Btn ButtonOf(void* widget) {
    for (int i = 0; i < kBtnCount; ++i)
        if (g_cell[i].btn == widget) return static_cast<Btn>(i);
    return kBtnCount;
}

void OnReply(std::string_view line) {
    ShowReply(Wide(std::string(line).c_str()));
}

void OnBandClicked(void* widget, void*) {
    if (!page_state::PageShown()) return;
    const Btn b = ButtonOf(widget);
    if (b == kBtnCount) return;
    // The drill's stale-index red resolves the target by the first row of the window instead of by the pick.
    const M::Entry* e = dev::Red("stale") ? M::At(pool::RowList().FirstRank()) : M::ByPlayerNo(M::PickedNo());
    if (!e || !Offered(b, *e, M::ViewerIsHost())) return;
    ShowReply(L"");
    const std::string target = "#" + std::to_string(e->playerNo);
    const bool wasBan = g_armBan == e->playerNo;
    const bool wasCremate = g_armCremate == e->playerNo;
    BandClearArms();
    switch (b) {
    case kTp:     coop::command_sync::Submit("tp " + target); break;
    case kTphere: coop::command_sync::Submit("tphere " + target); break;
    case kKick:   coop::command_sync::Submit("kick " + target); break;
    case kRestore:
        if (!e->synthetic) coop::dev::restore_vitals::RestoreFor(e->slot);
        break;
    case kBan:
        if (wasBan || dev::Red("armtwice")) coop::command_sync::Submit("banid " + target);
        else g_armBan = e->playerNo;
        break;
    case kCremate:
        if (wasCremate || dev::Red("armtwice_crem")) coop::command_sync::Submit("cremate " + target);
        else g_armCremate = e->playerNo;
        break;
    default: break;
    }
    BandRefresh();
}

}  // namespace

bool BuildBand(void* column, void* donorBtn) {
    constexpr Btn kLayout[kRows][2] = {{kTp, kTphere}, {kRestore, kCremate}, {kKick, kBan}};
    for (int r = 0; r < kRows; ++r) {
        void* const row = NS::Spawn(L"HorizontalBox", column);
        if (!row) return false;
        if (void* s = NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
        for (int c = 0; c < 2; ++c) {
            const Btn b = kLayout[r][c];
            if (!MakeCell(row, donorBtn, b, b == kCremate || b == kBan, c == 1)) {
                UE_LOGE("pause_players: a band button did not build");
                ForgetBand();
                return false;
            }
            if (!WC::BindClicked(g_cell[b].btn, &OnBandClicked)) {
                UE_LOGE("pause_players: a band button's click could not be bound");
                ForgetBand();
                return false;
            }
        }
        g_row[r] = row;
    }
    BandRefresh();
    return true;
}

bool BuildReplyLine(void* column) {
    void* const t = NS::AddText(column, L"", 12, NS::BtnLabel(), NS::kJustLeft, 0.f);
    if (!t) return false;
    U::SetAutoWrapText(t, true);
    if (void* s = NS::SlotOf(t)) NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 4.f, 0.f, 0.f);
    g_reply = t;
    return true;
}

void BandRefresh() {
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    const bool host = M::ViewerIsHost();
    // With nothing picked the band shows greyed, as the mock draws it: the buttons this viewer would be offered for another
    // player, disabled until a row is picked.
    M::Entry preview;
    preview.worldReady = true;
    const M::Entry* const offerFor = e ? e : &preview;
    bool shown[kBtnCount] = {};
    for (int i = 0; i < kBtnCount; ++i) shown[i] = Offered(static_cast<Btn>(i), *offerFor, host);
    // An arm outlives neither its button nor its target.
    if (!shown[kBan] || !e || g_armBan != e->playerNo) g_armBan = 0;
    if (!shown[kCremate] || !e || g_armCremate != e->playerNo) g_armCremate = 0;
    bool any = false;
    for (int i = 0; i < kBtnCount; ++i) {
        if (!g_cell[i].box) continue;
        cache::PutVisible(g_cell[i].box, g_visCell[i], shown[i] ? 0 : 1);
        any = any || (shown[i] && e);
        const int enabled = (shown[i] && e) ? 1 : 0;
        if (g_cell[i].btn && g_enabled[i] != enabled && U::SetWidgetEnabled(g_cell[i].btn, enabled != 0)) g_enabled[i] = enabled;
    }
    page_state::SetBandAnyShown(any);
    const int armed[2] = {g_armBan != 0 ? 1 : 0, g_armCremate != 0 ? 1 : 0};
    const Btn armable[2] = {kBan, kCremate};
    for (int i = 0; i < 2; ++i) {
        if (!g_cell[armable[i]].btn || g_armedLabel[i] == armed[i]) continue;
        SetLabel(armable[i], armed[i] != 0);
        g_armedLabel[i] = armed[i];
    }
    for (int r = 0; r < kRows; ++r)
        if (g_row[r]) cache::PutVisible(g_row[r], g_visRow[r], (shown[2 * r] || shown[2 * r + 1]) ? 0 : 1);
}

void BandClearArms() {
    g_armBan = 0;
    g_armCremate = 0;
}

void BandClose() {
    BandClearArms();
    ShowReply(L"");
}

void ShowReply(const std::wstring& text) {
    if (g_reply) E::SetWidgetText(g_reply, text.c_str());
}

std::wstring ReplyNow() {
    std::wstring out;
    if (g_reply) ui::mod_settings::calls::GetText(g_reply, L"TextBlock", L"GetText", out);
    return out;
}

void ForgetBand() {
    for (Cell& c : g_cell) {
        if (c.btn) WC::Unbind(c.btn);
        c = Cell{};
    }
    for (void*& r : g_row) r = nullptr;
    g_reply = nullptr;
    g_armBan = g_armCremate = 0;
    page_state::SetBandAnyShown(false);
    for (int& s : g_enabled) s = -1;
    for (int& v : g_visCell) v = -1;
    for (int& v : g_visRow) v = -1;
    for (int& l : g_armedLabel) l = -1;
}

void* BandButtonOf(int which) { return (which >= 0 && which < kBtnCount) ? g_cell[which].btn : nullptr; }

std::wstring BandLabelNow(int which) {
    std::wstring out;
    if (which < 0 || which >= kBtnCount) return out;
    if (void* t = U::ChildAt(g_cell[which].btn, 0)) ui::mod_settings::calls::GetText(t, L"TextBlock", L"GetText", out);
    return out;
}

void ReplyOpen() { coop::command_sync::AddReplyObserver(&OnReply); }
void ReplyClose() { coop::command_sync::RemoveReplyObserver(&OnReply); }

}  // namespace ui::pause_players::detail
