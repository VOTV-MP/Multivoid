// ui/pause_players/pause_players_band.cpp -- the Players page's action buttons and its reply line. See ui/pause_players/pause_players.h.
//
// Six buttons in three rows of two cells: Teleport to them | Bring them here; Restore vitals | Send to the crematorium...
// (host only); Kick | Ban.... A hidden button leaves its cell empty and a row with both hidden collapses; with nothing
// picked the buttons this viewer could be offered show greyed (disabled). A press sends a command line through
// command_sync::Submit (the vitals refill is a direct call), aimed at the picked player's number read at the press from the
// model's current row. The UI judges nothing: the host's own check decides and its reply comes back to the reply line.
// Ban... opens the ban window (ui/moderation_window), which asks before it sends. The crematorium needs two presses: the first
// arms the picked player's number; any other press, a pick change, the close, or the picked player's row going or being
// taken by another player drops the arm. A change of the row's ping or mic does not.
// The host's Ban and Unban, from this band or from the record lists, say what became of them in words on the reply line.
// A host's page also has Bring everyone here and Restore everyone's vitals under a divider, enabled while another player is
// in the list.

#include "ui/pause_players/pause_players.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/restore_vitals.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/moderation.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/session/teleport_client.h"
#include "l10n/l10n.h"
#include "coop/text/utf8_codec.h"
#include "ui/moderation_window.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_kit.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_pool.h"
#include "ui/pause_players/pause_players_state.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>
#include <string_view>
#include <utility>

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
constexpr float kEveryoneAirPx = 12.f;   // above the divider under Kick | Ban

struct Cell {
    void* box = nullptr;   // the SizeBox that holds the button: collapsing it empties the cell
    void* btn = nullptr;
};

Cell  g_cell[kBtnCount];
void* g_row[kRows] = {};
void* g_reply = nullptr;
unsigned short g_armCremate = 0;   // the playerNo a first crematorium press armed, 0 = none
unsigned g_handled = 0;   // [dev] runs of the page buttons' handlers, for the drill
int   g_enabled[kBtnCount] = {-1, -1, -1, -1, -1, -1};   // the enabled state last written to each button; -1 = none yet
// The visibility each cell and row holds and whether the crematorium's label reads as armed (-1 = none written yet), so a
// refresh that changes nothing dispatches nothing (ui/pause_players/pause_players_cache.h).
int   g_visCell[kBtnCount] = {-1, -1, -1, -1, -1, -1};
int   g_visRow[kRows] = {-1, -1, -1};
int   g_armedLabel = -1;
// The host's two buttons for everyone, and the enabled state last written to each.
enum Everyone { kBringAll, kRestoreAll, kEveryoneCount };
void* g_everyone[kEveryoneCount] = {};
int   g_everyoneOn[kEveryoneCount] = {-1, -1};

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const char* LabelOf(Btn b, bool armed) {
    switch (b) {
    case kTp:      return l10n::T("Teleport to them");
    case kTphere:  return l10n::T("Bring them here");
    case kRestore: return l10n::T("Restore vitals");
    case kCremate: return armed ? l10n::T("Confirm crematorium") : l10n::T("Send to the crematorium...");
    case kKick:    return l10n::T("Kick");
    case kBan:     return l10n::T("Ban...");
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
    g_cell[b].btn = kit::HalfButton(row, donorBtn, Wide(LabelOf(b, false)).c_str(), second, &g_cell[b].box);
    if (!g_cell[b].btn) return false;
    if (danger) NS::TintDanger(g_cell[b].btn);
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

// The host's ban or unban on its way: the id its answer looks up in the ban list, and the nick it names.
struct Asked {
    std::string id;
    std::string nick;
};
Asked g_asked;

bool InBanList(const std::string& id) { return !coop::ban_list::IdsWithPrefix(id).empty(); }

// The command's answer to a ban: the list is read, not the line, which says why not when the id is not in it.
void OnBanAnswer(std::string_view line) {
    if (!InBanList(g_asked.id)) {
        OnReply(line);
        return;
    }
    if (g_asked.nick.empty()) {
        ShowReply(Wide(l10n::T("The player is banned.")));
        return;
    }
    char said[256];
    const int n = l10n::Fmt(said, sizeof(said), l10n::T("You banned %s."), g_asked.nick.c_str());
    ShowReply(n < 0 ? std::wstring() : Wide(said));
}

void OnUnbanAnswer(std::string_view line) {
    if (InBanList(g_asked.id)) {
        OnReply(line);
        return;
    }
    if (g_asked.nick.empty()) {
        ShowReply(Wide(l10n::T("The player is unbanned.")));
        return;
    }
    char said[256];
    const int n = l10n::Fmt(said, sizeof(said), l10n::T("You unbanned %s."), g_asked.nick.c_str());
    ShowReply(n < 0 ? std::wstring() : Wide(said));
}

// The ban's question for the picked row. A host knows whether an address can be refused; a guest does not, so it leaves
// the address to the host.
void AskBanOfRow(const M::Entry& e) {
    ui::moderation_window::Target t;
    t.nick = e.nick;
    t.who = CommandWordOf(e.slot, e.playerNo);
    t.address = M::ViewerIsHost() ? coop::moderation::AddressStateOf(e.slot) : coop::moderation::AddressState::HostDecides;
    AskBan(std::move(t));
}

void OnBandClicked(void* widget, void*) {
    if (!page_state::PageShown()) return;
    const Btn b = ButtonOf(widget);
    if (b == kBtnCount) return;
    ++g_handled;
    // The drill's stale-index red resolves the target by the first row of the window instead of by the pick.
    const M::Entry* e = dev::Red("stale") ? M::At(pool::RowList().FirstRank()) : M::ByPlayerNo(M::PickedNo());
    if (!e || !Offered(b, *e, M::ViewerIsHost())) return;
    ShowReply(L"");
    const std::string target = "#" + std::to_string(e->playerNo);
    const bool wasCremate = g_armCremate == e->playerNo;
    BandClearArms();
    switch (b) {
    case kTp:     coop::command_sync::Submit("tp " + target); break;
    case kTphere: coop::command_sync::Submit("tphere " + target); break;
    case kKick:   coop::command_sync::Submit("kick " + target); break;
    case kRestore:
        if (!e->synthetic) coop::dev::restore_vitals::RestoreFor(e->slot);
        break;
    case kBan:    AskBanOfRow(*e); break;
    case kCremate:
        if (wasCremate || dev::Red("armtwice_crem")) coop::command_sync::Submit("cremate " + target);
        else g_armCremate = e->playerNo;
        break;
    default: break;
    }
    BandRefresh();
}

// Neither call reports what became of it, so the reply line says nothing.
void OnEveryoneClicked(void* widget, void*) {
    if (!page_state::PageShown()) return;
    if (widget != g_everyone[kBringAll] && widget != g_everyone[kRestoreAll]) return;
    ++g_handled;
    ShowReply(L"");
    BandClearArms();   // another press
    if (widget == g_everyone[kBringAll]) coop::teleport_client::TeleportClientsToHost();
    else coop::dev::restore_vitals::Restore();
    BandRefresh();
}

// The divider under the band and the two buttons under it.
bool BuildEveryoneRow(void* column, void* donorBtn) {
    void* const rule = ui::native_screen_rows::AddDivider(column);
    if (!rule) return false;
    NS::SetSlotPadding(NS::SlotOf(rule), P::off::UVerticalBoxSlot_Padding, 0.f, kEveryoneAirPx, 0.f, 0.f);
    void* const row = NS::Spawn(L"HorizontalBox", column);
    if (!row) return false;
    if (void* s = NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, sizes::kActionGapPx, 0.f, 0.f);
    void* box = nullptr;   // neither button is ever collapsed
    g_everyone[kBringAll] = kit::HalfButton(row, donorBtn, Wide(l10n::T("Bring everyone here")).c_str(), false, &box);
    g_everyone[kRestoreAll] =
        kit::HalfButton(row, donorBtn, Wide(l10n::T("Restore everyone's vitals")).c_str(), true, &box);
    for (void* b : g_everyone)
        if (!b || !WC::BindClicked(b, &OnEveryoneClicked)) return false;
    return true;
}

}  // namespace

bool BuildBand(void* column, void* donorBtn, bool host) {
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
    if (host && !BuildEveryoneRow(column, donorBtn)) {
        UE_LOGE("pause_players: the buttons for everyone did not build or bind");
        ForgetBand();
        return false;
    }
    BandRefresh();
    return true;
}

std::string CommandWordOf(int slot, unsigned short playerNo) {
    const std::string id = M::ViewerIsHost() ? coop::moderation::ProvedIdOf(slot, playerNo) : std::string();
    return id.empty() ? "#" + std::to_string(playerNo) : id;   // the command judges what the number names
}

void AskBan(ui::moderation_window::Target target) {
    // A guest's command is answered by the host later, on the reply's usual way.
    if (M::ViewerIsHost()) {
        g_asked = Asked{target.who, target.nick};
        target.answer = &OnBanAnswer;
    }
    ui::moderation_window::Open(target);
}

void SubmitUnban(const std::string& id, const std::string& nick) {
    g_asked = Asked{id, nick};
    ShowReply(L"");
    coop::command_sync::Submit("unban " + id, &OnUnbanAnswer);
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
    // The buttons for everyone need somebody else in the list.
    bool others = false;
    for (int i = 0; i < M::Count() && !others; ++i) others = !M::At(i)->isLocal;
    for (int i = 0; i < kEveryoneCount; ++i)
        if (g_everyone[i] && g_everyoneOn[i] != (others ? 1 : 0) && U::SetWidgetEnabled(g_everyone[i], others))
            g_everyoneOn[i] = others ? 1 : 0;
    const int armed = g_armCremate != 0 ? 1 : 0;
    if (g_cell[kCremate].btn && g_armedLabel != armed) {
        SetLabel(kCremate, armed != 0);
        g_armedLabel = armed;
    }
    for (int r = 0; r < kRows; ++r)
        if (g_row[r]) cache::PutVisible(g_row[r], g_visRow[r], (shown[2 * r] || shown[2 * r + 1]) ? 0 : 1);
}

void BandClearArms() { g_armCremate = 0; }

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
    for (void*& b : g_everyone) {
        if (b) WC::Unbind(b);
        b = nullptr;
    }
    for (int& s : g_everyoneOn) s = -1;
    g_reply = nullptr;
    g_armCremate = 0;
    page_state::SetBandAnyShown(false);
    for (int& s : g_enabled) s = -1;
    for (int& v : g_visCell) v = -1;
    for (int& v : g_visRow) v = -1;
    g_armedLabel = -1;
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

namespace ui::pause_players::dev {
void* EveryoneButton(int which) {
    return which >= 0 && which < detail::kEveryoneCount ? detail::g_everyone[which] : nullptr;
}
unsigned PageButtonsHandled() { return detail::g_handled; }
}  // namespace ui::pause_players::dev
