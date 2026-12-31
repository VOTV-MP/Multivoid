// ui/pause_players/pause_players_band.cpp -- the Players page's action buttons and its reply line. See ui/pause_players/pause_players.h.
//
// Nine buttons in five rows: I am stuck (its own row, on the viewer's own row alone); Teleport to them | Bring them here;
// Restore vitals | Send to the crematorium... (host only); Strike with lightning | Lightning x10 when outside (host only);
// Kick | Ban.... A hidden button leaves its cell empty, a row with
// nothing shown collapses, and with nothing picked those another player's row could offer show greyed. A press sends a
// command line through command_sync::Submit (the vitals refill and I am stuck are direct calls), aimed at the picked
// player's number read from the model's current row. The UI judges nothing: the host's check decides and its reply comes
// to the reply line; nobody judges I am stuck, a player's own body being its machine's to place.
// While cheats are off the cheat buttons collapse (Teleport to them by its bit, Restore vitals and the two buttons for
// everyone by the switch); a change of the switch reaches the standing page as a change of the viewer's grants.
// Ban... opens the ban window (ui/moderation_window), which asks first. The crematorium needs two presses: the first arms
// the picked player's number; any other press, a pick change, the close, or that row going or changing hands drops the arm,
// a change of its ping or mic does not. The second lightning button owes the picked player ten strikes, or calls off what they are
// still owed (coop/moderation/lightning_verdict), and its label follows the list on the standing page. The host's Ban and Unban, from here or the record lists, are told on the reply line.
// A host's page also has Bring everyone here and Restore everyone's vitals under a divider, enabled while another player is
// in the list.

#include "ui/pause_players/pause_players.h"

#include "coop/cheats/self_teleport.h"
#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/restore_vitals.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/lightning_list.h"
#include "coop/moderation/lightning_verdict.h"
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
#include "ue_wrap/engine/widget_state.h"

#include <array>
#include <cstddef>
#include <optional>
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
namespace ST = coop::cheats::self_teleport;
namespace WCh = coop::cheats::world_cheats;
namespace LL = coop::lightning_list;
namespace LV = coop::lightning_verdict;

// The numbers BandButtonOf takes. In the layout, kBtnCount is the empty half of a row.
enum Btn { kTp, kTphere, kRestore, kCremate, kKick, kBan, kStuck, kBolt, kBoltOwed, kBtnCount };
constexpr int kRows = 5;
constexpr Btn kLayout[kRows][2] = {{kStuck, kBtnCount}, {kTp, kTphere}, {kRestore, kCremate}, {kBolt, kBoltOwed}, {kKick, kBan}};
constexpr float kEveryoneAirPx = 12.f;   // above the divider under Kick | Ban

struct Cell {
    void* box = nullptr;   // the SizeBox that holds the button: collapsing it empties the cell
    void* btn = nullptr;
};

// A cache of what the widgets hold, before anything was written to them.
template <std::size_t N>
constexpr std::array<int, N> NoneWritten() {
    std::array<int, N> a{};
    for (int& v : a) v = -1;
    return a;
}

Cell  g_cell[kBtnCount];
void* g_row[kRows] = {};
void* g_reply = nullptr;
unsigned short g_armCremate = 0;   // the playerNo a first crematorium press armed, 0 = none
unsigned g_handled = 0;   // [dev] runs of the page buttons' handlers, for the drill
std::array<int, kBtnCount> g_enabled = NoneWritten<kBtnCount>();   // the enabled state last written to each button
// The visibility each cell and row holds and whether the crematorium's label reads as armed (-1 = none written yet), so a
// refresh that changes nothing dispatches nothing (ui/pause_players/pause_players_cache.h).
std::array<int, kBtnCount> g_visCell = NoneWritten<kBtnCount>();
std::array<int, kRows> g_visRow = NoneWritten<kRows>();
int   g_armedLabel = -1;
int   g_owedLabel = -1;          // the strikes the owed button's label was written for, -1 = as built
uint32_t g_owedSeen = 0;         // the list's revision the band last showed
// The host's two buttons for everyone, and the enabled state last written to each.
enum Everyone { kBringAll, kRestoreAll, kEveryoneCount };
void* g_everyone[kEveryoneCount] = {};
std::array<int, kEveryoneCount> g_everyoneOn = NoneWritten<kEveryoneCount>();
void* g_everyoneRule = nullptr;   // the divider over them and their row, which collapse while cheats are off
void* g_everyoneRow = nullptr;
int   g_visEveryoneRule = -1;
int   g_visEveryoneRow = -1;

// The drill's red leaves Restore vitals standing while cheats are off.
bool RestoreStands() { return WCh::On() || dev::Red("cheats"); }

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const char* LabelOf(Btn b, bool armed) {
    switch (b) {
    case kTp:      return l10n::T("Teleport to them");
    case kTphere:  return l10n::T("Bring them here");
    case kRestore: return l10n::T("Restore vitals");
    case kCremate: return armed ? l10n::T("Confirm crematorium") : l10n::T("Send to the crematorium...");
    case kKick:    return l10n::T("Kick");
    case kBan:     return l10n::T("Ban...");
    case kStuck:   return l10n::T("I am stuck");
    case kBolt:    return l10n::T("Strike with lightning");
    case kBoltOwed: return l10n::T("Lightning x10 when outside");
    default:       return "";
    }
}

// Whether `b` is offered for the picked row. I am stuck: on the viewer's own row alone, to every player of a co-op game.
// Any other: the viewer holds the bit (a bit is display only; the host judges), the row is not the viewer's own, on the
// host the target is world-ready. The host's own row is never brought, kicked, banned or sent to the crematorium.
bool Offered(Btn b, const M::Entry& e, bool hostViewer) {
    if (b == kStuck) return e.isLocal;
    if (e.isLocal) return false;
    if (hostViewer && !e.worldReady) return false;
    switch (b) {
    case kTp:      return LG::Has(Projected::Tp);
    case kTphere:  return LG::Has(Projected::Tphere) && !e.isHost;
    case kRestore: return hostViewer && RestoreStands();
    case kCremate: return (hostViewer || LG::Has(Projected::Cremate)) && !e.isHost;
    case kKick:    return LG::Has(Projected::Kick) && !e.isHost;
    case kBan:     return LG::Has(Projected::Ban) && !e.isHost;
    case kBolt:
    case kBoltOwed: return hostViewer && !e.isHost;
    default:       return false;
    }
}

void SetLabel(Btn b, bool armed) {
    if (void* t = U::ChildAt(g_cell[b].btn, 0)) E::SetWidgetText(t, Wide(LabelOf(b, armed)).c_str());
}

// The crematorium's button says whether its next press confirms; written only when that changes.
void PaintCremateLabel() {
    const int armed = g_armCremate != 0 ? 1 : 0;
    if (!g_cell[kCremate].btn || g_armedLabel == armed) return;
    SetLabel(kCremate, armed != 0);
    g_armedLabel = armed;
}

// The owed button's label: what it would do, or what it would call off; written only when that changes.
void PaintOwedLabel(const M::Entry* e) {
    const int left = e ? LV::OwedTo(e->slot) : 0;
    if (!g_cell[kBoltOwed].btn || g_owedLabel == left || (g_owedLabel < 0 && left == 0)) return;
    if (left == 0) {
        SetLabel(kBoltOwed, false);
    } else if (void* t = U::ChildAt(g_cell[kBoltOwed].btn, 0)) {
        char said[128];
        if (l10n::Fmt(said, sizeof(said), l10n::T("Call off the lightning (%d)"), left) < 0) return;
        E::SetWidgetText(t, Wide(said).c_str());
    }
    g_owedLabel = left;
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
    ShowReply(coop::command_sync::Worded(line, Wide(std::string(line).c_str())));
}

// I am stuck: the body is moved at the press, and the reply line says what came of it.
void GetUnstuck() {
    switch (ST::Unstuck()) {
    case ST::Unstick::Moved:       ShowReply(Wide(l10n::T("You were moved to the nearest safe floor."))); break;
    case ST::Unstick::NoSafePlace: ShowReply(Wide(l10n::T("No safe place to land there."))); break;
    case ST::Unstick::CannotMove:  ShowReply(Wide(l10n::T("You could not be moved."))); break;
    }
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

void ShowNamed(const char* format, const std::string& nick) {
    char said[256];
    const int n = l10n::Fmt(said, sizeof(said), format, nick.c_str());
    ShowReply(n < 0 ? std::wstring() : Wide(said));
}

void StrikeNow(const M::Entry& e) {
    switch (LV::StrikeNow(e.slot)) {
    case LV::Answer::Struck:   ShowNamed(l10n::T("Lightning struck %s."), e.nick); break;
    case LV::Answer::NotHere:  ShowNamed(l10n::T("%s is not in this world now."), e.nick); break;
    case LV::Answer::Dead:     ShowNamed(l10n::T("%s is dead now."), e.nick); break;
    case LV::Answer::NoStrike: ShowReply(Wide(l10n::T("The game made no lightning."))); break;
    }
}

void OweOrCallOff(const M::Entry& e) {
    if (e.synthetic) return;
    const bool owed = LV::OwedTo(e.slot) > 0;
    LV::Owe(e.slot, owed ? 0 : LL::kMost);
    ShowNamed(owed ? l10n::T("The lightning for %s is called off.")
                   : l10n::T("Lightning will strike %s 10 times after a minute under the open sky."), e.nick);
}

void CremateArmOff() {
    g_armCremate = 0;
    PaintCremateLabel();   // a press on the rights block repaints no band, so the label is written here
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
    DropArm();
    switch (b) {
    case kTp:     coop::command_sync::Submit("tp " + target); break;
    case kTphere: coop::command_sync::Submit("tphere " + target); break;
    case kKick:   coop::command_sync::Submit("kick " + target); break;
    case kRestore:
        if (!e->synthetic) coop::dev::restore_vitals::RestoreFor(e->slot);
        break;
    case kBan:    AskBanOfRow(*e); break;
    case kStuck:  GetUnstuck(); break;
    case kBolt:   StrikeNow(*e); break;
    case kBoltOwed: OweOrCallOff(*e); break;
    case kCremate:
        if (wasCremate || dev::Red("armtwice_crem")) coop::command_sync::Submit("cremate " + target);
        else {
            g_armCremate = e->playerNo;
            HoldArm(&CremateArmOff);
        }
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
    DropArm();   // another press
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
    g_everyoneRule = rule;
    g_everyoneRow = row;
    void* box = nullptr;   // neither button collapses alone: the row does
    g_everyone[kBringAll] = kit::HalfButton(row, donorBtn, Wide(l10n::T("Bring everyone here")).c_str(), false, &box);
    g_everyone[kRestoreAll] =
        kit::HalfButton(row, donorBtn, Wide(l10n::T("Restore everyone's vitals")).c_str(), true, &box);
    for (void* b : g_everyone)
        if (!b || !WC::BindClicked(b, &OnEveryoneClicked)) return false;
    return true;
}

}  // namespace

bool BuildBand(void* column, void* donorBtn, bool host) {
    for (int r = 0; r < kRows; ++r) {
        void* const row = NS::Spawn(L"HorizontalBox", column);
        if (!row) return false;
        if (void* s = NS::AddVFill(column, row, 0.f, NS::kFill, NS::kTop))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 6.f, 0.f, 0.f);
        for (int c = 0; c < 2; ++c) {
            const Btn b = kLayout[r][c];
            if (b == kBtnCount) continue;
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
    if (void* s = NS::SlotOf(t))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, sizes::kLineInsetPx, 4.f, sizes::kLineInsetPx, 0.f);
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
        // The details' line under the pick speaks of the buttons that act on another player.
        if (i != kStuck) any = any || (shown[i] && e);
        const int enabled = (shown[i] && e) ? 1 : 0;
        if (g_cell[i].btn && g_enabled[i] != enabled && U::SetWidgetEnabled(g_cell[i].btn, enabled != 0)) g_enabled[i] = enabled;
    }
    page_state::SetBandAnyShown(any);
    // The buttons for everyone are cheats, and need somebody else in the list.
    const int everyoneVis = WCh::On() ? 0 : 1;
    if (g_everyoneRule) cache::PutVisible(g_everyoneRule, g_visEveryoneRule, everyoneVis);
    if (g_everyoneRow) cache::PutVisible(g_everyoneRow, g_visEveryoneRow, everyoneVis);
    bool others = false;
    for (int i = 0; i < M::Count() && !others; ++i) others = !M::At(i)->isLocal;
    for (int i = 0; i < kEveryoneCount; ++i)
        if (g_everyone[i] && g_everyoneOn[i] != (others ? 1 : 0) && U::SetWidgetEnabled(g_everyone[i], others))
            g_everyoneOn[i] = others ? 1 : 0;
    PaintCremateLabel();
    g_owedSeen = LL::Revision();
    PaintOwedLabel(e);
    for (int r = 0; r < kRows; ++r) {
        bool some = false;
        for (const Btn b : kLayout[r]) some = some || (b != kBtnCount && shown[b]);
        if (g_row[r]) cache::PutVisible(g_row[r], g_visRow[r], some ? 0 : 1);
    }
}

void BandFollow() {
    if (g_owedSeen != LL::Revision()) BandRefresh();
}

void BandClose() {
    DropArm();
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
    g_everyoneOn = NoneWritten<kEveryoneCount>();
    g_everyoneRule = g_everyoneRow = nullptr;
    g_visEveryoneRule = g_visEveryoneRow = -1;
    g_reply = nullptr;
    g_armCremate = 0;
    page_state::SetBandAnyShown(false);
    g_enabled = NoneWritten<kBtnCount>();
    g_visCell = NoneWritten<kBtnCount>();
    g_visRow = NoneWritten<kRows>();
    g_armedLabel = -1;
    g_owedLabel = -1;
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
// Whether a widget of the page stands, as the widget itself holds it.
static bool Standing(void* widget) {
    const std::optional<uint8_t> vis = widget ? ue_wrap::umg::WidgetVisibility(widget) : std::nullopt;
    return vis && *vis != 1;   // ESlateVisibility::Collapsed
}
bool BandShown(int which) {
    for (int r = 0; r < detail::kRows; ++r)
        for (const detail::Btn b : detail::kLayout[r])
            if (b == which && which != detail::kBtnCount)
                return Standing(detail::g_cell[which].box) && Standing(detail::g_row[r]);
    return false;
}
bool EveryoneRowShown() { return Standing(detail::g_everyoneRow); }
bool EveryoneDividerShown() { return Standing(detail::g_everyoneRule); }
unsigned PageButtonsHandled() { return detail::g_handled; }
void PressBand(int which) {
    if (void* const button = detail::BandButtonOf(which)) detail::OnBandClicked(button, nullptr);
}
}  // namespace ui::pause_players::dev
