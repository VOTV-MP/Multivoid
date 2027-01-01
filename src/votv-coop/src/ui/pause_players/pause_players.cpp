// ui/pause_players/pause_players.cpp -- the Players page's edges and identity. See ui/pause_players/pause_players.h.

#include "ui/pause_players/pause_players.h"

#include "ui/pause_players/pause_players_dev.h"

#include "coop/cheats/world_cheats.h"
#include "coop/content_policy/offer.h"
#include "coop/dev/content_button_drill.h"   // the drill's red-arm seam
#include "coop/moderation/ban_list.h"
#include "coop/moderation/seen_players.h"
#include "coop/player/roster.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_shown.h"
#include "coop/session/host_access.h"
#include "coop/session/host_code.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_ready.h"
#include "coop/session/session_ended.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "l10n/l10n.h"
#include "ui/chat/chat_editor.h"
#include "ui/host_access_window.h"
#include "ui/moderation_window.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"
#include "ui/native_screen_footer.h"
#include "ui/native_screen_page.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_page.h"
#include "ui/pause_players/pause_players_pool.h"
#include "ui/pause_players/pause_players_records.h"
#include "ui/pause_players/pause_players_rights.h"
#include "ui/pause_players/pause_players_state.h"
#include "ui/skin_thumbs.h"
#include "ui/world_rules_window.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace ui::pause_players {
namespace {

namespace U  = ue_wrap::umg;
namespace NS = ui::native_screen;
namespace M  = ui::pause_players::model;
namespace sg = ue_wrap::script_gate;

constexpr const char* kTag = "pause_players";

UE_FACT_FN(kRowEnterPause, "pause_players", L"ui_menu_C", L"enterPause", Declared);
UE_FACT_FN(kRowResume, "pause_players", L"ui_menu_C", L"resume", Declared);
UE_FACT_FN(kRowTickerPaused, "pause_players", L"ticker_paused_C", L"ReceiveTick", Declared);

constexpr int kTagEnter = 0x50504C30;    // 'PPL0'
constexpr int kTagResume = 0x50504C31;   // 'PPL1'
constexpr int kTagTicker = 0x50504C32;   // 'PPL2'

// One menu instance's state: everything below belongs to g_menu and is dropped when it dies.
ue_wrap::CachedObjRef g_menu;
ue_wrap::CachedObjRef g_pageRoot;
detail::Page          g_page;
bool                  g_pageBuilt = false;
int32_t               g_pageIndex = -1;
NS::PageOwner         g_owner(kTag);

dev::Counts g_seen;
dev::EndView g_end;

bool g_watchEnter = false;
bool g_watchResume = false;
bool g_watchTicker = false;
bool g_deadSaid = false;
bool g_heldSaid = false;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

// ---- the watches ---------------------------------------------------------------------------------------------------

void OnEnterPausePost(const sg::Call& c);
void OnResumePost(const sg::Call& c);
void OnTickerPost(const sg::Call& c);

// Registers what is not registered yet. A name watch settles at the call: a refusal is final, except a gate not installed yet,
// the one a later call mends.
void RegisterWatches() {
    if (!sg::IsInstalled()) return;
    if (!g_watchEnter) g_watchEnter = sg::WatchName(kRowEnterPause, kTagEnter, nullptr, &OnEnterPausePost);
    if (!g_watchResume) g_watchResume = sg::WatchName(kRowResume, kTagResume, nullptr, &OnResumePost);
    if (!g_watchTicker) g_watchTicker = sg::WatchName(kRowTickerPaused, kTagTicker, nullptr, &OnTickerPost);
}

bool WatchesLive() {
    return g_watchEnter && g_watchResume && g_watchTicker && sg::NameWatchLive(kRowEnterPause, kTagEnter) &&
           sg::NameWatchLive(kRowResume, kTagResume) && sg::NameWatchLive(kRowTickerPaused, kTagTicker);
}

// ---- the open page's observers ------------------------------------------------------------------------------------

void Validate();   // identity, below: every entry starts with it

// The Custom content button is on screen only while there is a window to reopen (coop/content_policy/offer.h). It and the
// files line say the one number: how many of the host's files this PC does not have for want of a yes.
void ShowContentButton(coop::content_policy::offer::Reopenable can) {
    if (!g_pageBuilt) return;
    detail::ShowMissingFiles(can.pending);
    // The content_button_drill's red arm shows it whether or not there is a window to reopen.
    NS::SetFooterButtonShown(g_page.contentButton, can.shown || coop::dev::content_button_drill::IgnoresCanReopen());
    void* const text = U::ChildAt(g_page.contentButton, 0);
    if (!text) return;
    char label[96];
    if (can.pending != 0)
        l10n::Fmt(label, sizeof(label), l10n::Tc("players page button", "Custom content (%llu)"),
                  static_cast<unsigned long long>(can.pending));
    else
        std::snprintf(label, sizeof(label), "%s", l10n::Tc("players page button", "Custom content"));
    ue_wrap::engine::SetWidgetText(text, Wide(label).c_str());
}

// The host's page: tab `tab` is chosen. The Playing tab's two boxes show on it alone; the record lists show themselves.
void ChooseTab(records::Tab tab) {
    const uint8_t vis = tab == records::Tab::Playing ? 4 : 1;   // ESlateVisibility SelfHitTestInvisible / Collapsed
    ue_wrap::engine::SetWidgetVisibility(g_page.playing, vis);
    ue_wrap::engine::SetWidgetVisibility(g_page.playingSide, vis);
    records::Show(tab);
}

// The seen registry or the ban list changed while the page is shown.
void OnStores() {
    Validate();
    if (g_owner.Shown() && g_pageBuilt) records::Redraw();
}

// What the page shows beyond the list, which follows the pick, the rows and the viewer's bits. The band first: the details'
// description asks whether a button is on screen.
void RefreshWidgets() {
    detail::BandRefresh();
    detail::DetailsRefresh();
    detail::StatusRefresh();
}

// What a change of the model asks of the page. A row that appeared or went re-ranks everything; the band drops an arm whose
// player is no longer the pick. A changed row rebinds its card, and when it is the picked one the band and the details read it
// again: an armed crematorium stays armed through a ping or a mic change, since only the arm's player going or being
// replaced, another press, a pick change or the close drops it. Every part writes only the fields that moved.
void Redraw(const M::Change& c) {
    if (!g_pageBuilt) return;
    if (c.kind == M::Kind::Rank && dev::Red("joinleave")) return;   // the drill's red: no re-rank
    if (c.kind == M::Kind::Rank) {
        M::DropPickIfGone();
        pool::RowList().Refresh();
        pool::RowList().RepaintAll();
        RefreshWidgets();
    } else if (c.kind == M::Kind::Row) {
        pool::RowList().RebindRank(c.rank);
        if (c.rank == M::PickedRank()) {
            if (dev::Red("armkeep")) detail::DropArm();   // the drill's red: a change of the row drops the arm
            detail::BandRefresh();
            detail::DetailsRefresh();
        }
    }
}

// Always registered; each entry validates the menu and the page first, and acts only while the page is shown. The viewer's
// bits changed: the band's buttons read them again.
void OnBits(uint32_t, uint32_t) {
    Validate();
    if (dev::Red("perm") || !g_owner.Shown() || !g_pageBuilt) return;   // the drill's red: the bits are not read
    detail::BandRefresh();
    detail::DetailsRefresh();
}

// Always registered: that answer changed, whether or not the page is shown.
void OnCanReopenChanged(coop::content_policy::offer::Reopenable can) {
    Validate();
    ShowContentButton(can);
}

void OnRow(int slot) {
    Validate();
    if (g_pageBuilt) Redraw(M::ApplySlot(slot));
}

void OnMic(int slot) {
    Validate();
    if (g_pageBuilt) Redraw(M::ApplyMic(slot));
}

// Always registered: the host changed the running game's password, whether or not the page is shown.
void OnAccessChanged() {
    Validate();
    if (g_pageBuilt) detail::StatusRefresh();
}

// The skins the rows wear, asked of the picture bake (a name already known keeps its state).
void RequestSkins() {
    std::vector<std::string> names;
    for (int i = 0; i < M::Count(); ++i) {
        const M::Entry* e = M::At(i);
        if (e && !e->synthetic && !e->shown.empty()) names.push_back(e->shown);
    }
    if (!names.empty()) ui::skin_thumbs::Request(names, ui::skin_thumbs::Framing::Head);
}

// Always registered; acts only while the page is shown.
void OnSkin(int slot) {
    Validate();
    if (!g_owner.Shown() || !g_pageBuilt) return;
    const M::Change change = M::ApplySkin(slot);
    const M::Entry* e = M::At(M::RankOfSlot(slot));
    if (e && !e->shown.empty()) ui::skin_thumbs::Request({e->shown}, ui::skin_thumbs::Framing::Head);
    Redraw(change);
}

// ---- the page's close work -----------------------------------------------------------------------------------------

// The model side of the close work, safe when the widgets are gone: the page's windows down, the per-open observers off and
// the pick dropped.
void CloseModelWork() {
    ui::moderation_window::Close("the page closed");
    ui::host_access_window::Close("the page closed");
    ui::skin_thumbs::Hidden();
    coop::roster::SetRowObserver(nullptr);
    coop::voice_chat::SetMicObserver(nullptr);
    coop::ban_list::SetObserver(nullptr);
    coop::seen_players::SetObserver(nullptr);
    detail::ReplyClose();
    M::SetPick(0);
    records::Reset();
}

// One function for every way the page goes down while its widgets live: the model side, then the arms off, the details
// collapsed, the reply line empty and the Copy label restored.
void CloseWork() {
    CloseModelWork();
    detail::BandClose();
    detail::StatusClose();
    if (pool::RowList().Built()) {
        pool::RowList().RepaintAll();
        RefreshWidgets();
    }
}

void OpenWork() {
    ++g_seen.opened;
    coop::roster::Refresh();
    M::Seed();
    M::DropPickIfGone();
    RequestSkins();
    pool::RowList().Refresh();
    pool::RowList().RepaintAll();
    RefreshWidgets();
    ShowContentButton(coop::content_policy::offer::Button());
    coop::roster::SetRowObserver(&OnRow);
    coop::voice_chat::SetMicObserver(&OnMic);
    detail::ReplyOpen();
    // A host's page opens on Playing, its record lists read now and then on the stores' word.
    if (g_page.host) {
        if (!dev::Red("tabs")) {   // [dev] the drill's red: the lists hear nothing from the stores
            coop::ban_list::SetObserver(&OnStores);
            coop::seen_players::SetObserver(&OnStores);
        }
        records::Redraw();
        ChooseTab(records::Tab::Playing);
    }
}

// The owner is cleared the way a new menu clears it, and the page's own index is kept: the page is still built.
void ResetOwner() {
    g_owner.ForgetMenu();
    if (g_pageBuilt) g_owner.SetOurIndex(g_pageIndex);
}

void* Switcher(void* menu) { return NS::DonorField(menu, L"switcher_widgets"); }

// Takes the page down and hands the switcher back to the page it came from. Held (the index could not be read): the
// player is not left waiting on a tick this page does not run, so the owner is reset and the next press shows afresh.
void ClosePage(const char* why) {
    if (!g_owner.Shown()) return;
    ++g_seen.closed;
    CloseWork();
    void* const menu = g_menu.Get();
    void* const sw = menu ? Switcher(menu) : nullptr;
    if (g_owner.Hide(sw, why) == NS::PageOwner::HideResult::Held) {
        if (!g_heldSaid) UE_LOGW("%s: the switcher could not be read at '%s' -- the page is treated as closed", kTag, why);
        g_heldSaid = true;
        ResetOwner();
    }
}

// ---- identity ------------------------------------------------------------------------------------------------------

void DropPageWidgets() {
    if (g_pageBuilt) detail::ForgetPage(g_page);
    g_page = detail::Page{};
    g_pageBuilt = false;
    g_pageIndex = -1;
    g_pageRoot.Reset();
    g_owner.ForgetMenu();
}

// The menu died or was replaced: every widget of ours went with it.
void DropMenu() {
    ++g_seen.menuDrops;
    CloseModelWork();
    DropPageWidgets();
    detail::DropButton();
    g_menu.Reset();
}

// Every entry point starts here: a dead menu, or a page root that died alone, is dropped before anything reads them.
void Validate() {
    if (g_menu.Raw() && !g_menu.Alive() && !dev::Red("identity")) DropMenu();   // the red skips the identity check
    if (g_pageBuilt && !g_pageRoot.Alive()) {
        CloseModelWork();
        DropPageWidgets();
    }
}

// If our page is shown but the switcher left it (the game's Settings or Save moved it while the menu stayed open), the page's
// close work runs and the owner is cleared. Hide restores nothing when the index is no longer ours.
void Reconcile() {
    if (!g_owner.Shown()) return;
    void* const menu = g_menu.Get();
    void* const sw = menu ? Switcher(menu) : nullptr;
    const auto idx = sw ? U::SwitcherIndex(sw) : std::nullopt;
    if (idx && *idx != g_pageIndex) ClosePage("reconcile");
}

// ---- the page's own events -----------------------------------------------------------------------------------------

void OnBackClicked(void*, void*) {
    Validate();
    ClosePage("back");
}

void OnRulesClicked(void*, void*) {
    Validate();
    if (g_owner.Shown()) ui::world_rules_window::Open();
}

void OnContentClicked(void*, void*) {
    Validate();
    if (g_owner.Shown()) coop::content_policy::offer::Reopen();
}

// A tab's press is another press: the reply line empties and an armed crematorium is dropped.
void OnTabChosen(records::Tab tab) {
    Validate();
    if (!g_owner.Shown() || !g_page.host) return;
    detail::ShowReply(L"");
    detail::DropArm();
    ChooseTab(tab);
    RefreshWidgets();
}

void OnCardClicked(int rank) {
    Validate();
    if (!g_owner.Shown()) return;
    const M::Entry* e = M::At(rank);
    if (!e) return;
    M::SetPick(e->playerNo);
    detail::DropArm();
    pool::RowList().RepaintAll();
    RefreshWidgets();
}

// Whether the viewer hosts the running session, from a fresh roster snapshot.
bool HostsSession() {
    coop::roster::Refresh();
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    return snap.inSession && snap.localIsHost;
}

bool BuildAndAttach(void* menu) {
    void* const sw = Switcher(menu);
    if (!sw) {
        UE_LOGE("%s: the menu holds no switcher_widgets -- the page is not built", kTag);
        return false;
    }
    detail::PageHandlers h;
    h.back = &OnBackClicked;
    h.rules = &OnRulesClicked;
    h.content = &OnContentClicked;
    h.cardClicked = &OnCardClicked;
    h.tabChosen = &OnTabChosen;
    detail::Page page;
    if (!detail::BuildPage(menu, sw, HostsSession(), h, page)) return false;
    U::AddChild(sw, page.root);
    const int32_t idx = U::IndexOfChild(sw, page.root);
    if (idx < 0) {
        UE_LOGE("%s: the page did not join the switcher -- it is not built", kTag);
        detail::ForgetPage(page);
        return false;
    }
    g_page = page;
    g_pageBuilt = true;
    g_pageIndex = idx;
    g_pageRoot.Set(page.root);
    g_owner.SetOurIndex(idx);
    ShowContentButton(coop::content_policy::offer::Button());
    ++g_seen.built;
    UE_LOGI("%s: page built (switcher index %d)", kTag, idx);
    return true;
}

// The Players button's press: the reconcile, the build if needed, then the show.
void OnPlayersClicked(void*, void*) {
    Validate();
    void* const menu = g_menu.Get();
    if (!menu) {
        UE_LOGW("%s: the Players button was pressed with no live pause menu", kTag);
        return;
    }
    if (!dev::Red("reconcile")) Reconcile();   // the drill's red skips it
    if (!g_pageBuilt && !BuildAndAttach(menu)) return;
    void* const sw = Switcher(menu);
    if (g_owner.Show(sw, g_pageBuilt) != NS::PageOwner::ShowResult::Shown) return;
    OpenWork();
}

bool InSession() {
    coop::roster::Refresh();
    coop::roster::Snapshot snap;
    coop::roster::GetSnapshot(snap);
    return snap.inSession;
}

// ---- the two edges --------------------------------------------------------------------------------------------------

void OnEnterPausePost(const sg::Call& c) {
    void* const self = c.object;
    if (!self || !ue_wrap::ui_menu::IsPauseInstance(self)) return;
    ++g_seen.enter;
    Validate();
    if (!g_menu.Is(self)) {
        if (!dev::Red("identity")) DropMenu();
        g_menu.Set(self);
    }
    if (InSession()) {
        if (detail::EnsureButton(self, &OnPlayersClicked)) detail::ShowButton(true);
    } else {
        detail::ShowButton(false);
    }
    Reconcile();
    pauseEntered.Call(self);
}

// The game's own pause ticker has written Help & Info's label colour this frame: the Players label follows (ui/pause_players/pause_players_button.cpp).
void OnTickerPost(const sg::Call&) {
    if (!detail::ButtonShown()) return;
    detail::FollowHelpBlink(g_menu.Get());
}

void OnResumePost(const sg::Call& c) {
    void* const self = c.object;
    if (!self || !g_menu.Is(self)) return;
    Validate();
    ++g_seen.resume;
    ui::world_rules_window::Close("the pause menu closed");
    ui::chat_editor::Close("the pause menu closed");   // opened from the pause menu's Settings
    if (dev::Red("resume")) return;   // the drill's red: the close work is skipped
    ClosePage("resume");
    pauseResumed.Call(self);   // after the Players page has handed the switcher back, to a sibling under it too
}

// The session milestones: the watches are retried until the gate takes them, and one that is dead is said once. With the
// enterPause or resume watch dead no edge fires and no button appears; with the tick watch dead the label stays at its first colour.
void OnMilestone(const char* milestone) {
    if (std::strcmp(milestone, "hosting") != 0 && std::strcmp(milestone, "joined") != 0) return;
    RegisterWatches();
    if (!WatchesLive() && !g_deadSaid) {
        g_deadSaid = true;
        UE_LOGE("%s: a pause menu watch is not live (enterPause=%d resume=%d ticker_paused tick=%d) -- no Players button, or a "
                "label that does not follow Help & Info's blink, this run", kTag, g_watchEnter ? 1 : 0, g_watchResume ? 1 : 0,
                g_watchTicker ? 1 : 0);
    }
}

// The two reads the parts take through ui/pause_players/pause_players_state.h: the identity check first, then the page's own facts.
bool PageLive() {
    Validate();
    return g_pageBuilt;
}

bool PageShown() {
    Validate();
    return g_pageBuilt && g_owner.Shown();
}

}  // namespace

// A skin's picture is a render job timed across frames (one skin a frame while a surface that shows pictures is up), not a
// poll of a signalled state: the bake has no event, and the page is the surface that is up.
void OnPauseFrame(void* menu) {
    if (!g_menu.Is(menu)) return;
    Validate();
    if (!g_owner.Shown() || !g_pageBuilt) return;
    // The permission model announces no change, so the shown page compares its count and the rights', and the clock with
    // the second a painted answer runs out. When one moved the block has repainted, and the list's moderator marks are
    // read again.
    if (rights_block::Follow()) Redraw(M::ApplyModerators());
    ++g_seen.frames;
    if (ui::skin_thumbs::Pending() == 0) return;
    ui::skin_thumbs::Tick(true);
    pool::RebindSkinsReady();
}

// What the session end left, read at that moment for the drill: the button, the page, the switcher's index and the code store.
static void CaptureEnd() {
    void* const menu = g_menu.Get();
    void* const sw = menu ? Switcher(menu) : nullptr;
    const auto idx = sw ? U::SwitcherIndex(sw) : std::nullopt;
    g_end.buttonOn = detail::ButtonShown();
    g_end.pageShown = g_pageBuilt && g_owner.Shown();
    g_end.switcherIndex = idx ? *idx : -1;
    g_end.pageIndex = g_pageIndex;
    g_end.codeState = detail::JoinCodeStateNow();
    ++g_end.count;
}

void OnSessionEnd() {
    Validate();
    ui::world_rules_window::Close("session end");
    ui::moderation_window::Close("session end");
    ui::host_access_window::Close("session end");
    detail::ShowButton(false);
    if (!dev::Red("sessionend")) ClosePage("session end");   // the drill's red: the switcher is not handed back
    M::Clear();
    pool::RowList().Refresh();
    detail::StatusSessionEnd();
    if (pool::RowList().Built()) RefreshWidgets();
    CaptureEnd();
}

void OnLanguageChanged() {
    Validate();
    detail::RelabelButton();
    if (!g_pageBuilt) return;
    ClosePage("the language changed");
    if (void* const root = g_pageRoot.Get())
        if (void* const parent = U::WidgetParent(root)) U::RemoveChild(parent, root);
    DropPageWidgets();
}

namespace {

// The host's join code state (coop::host_code, on the game thread) as the status line's view.
void OnHostCodeChanged(const coop::host_code::View& v) {
    JoinCodeView view;
    switch (v.state) {
    case coop::host_code::State::Getting:     view.state = CodeState::Getting;     break;
    case coop::host_code::State::ServicesOff: view.state = CodeState::ServicesOff; break;
    case coop::host_code::State::Unreachable: view.state = CodeState::Unreachable; break;
    case coop::host_code::State::Unsupported: view.state = CodeState::Unsupported; break;
    case coop::host_code::State::Insecure:    view.state = CodeState::Insecure;    break;
    case coop::host_code::State::Code:        view.state = CodeState::Code;        break;
    case coop::host_code::State::Refused:     view.state = CodeState::Refused;     break;
    case coop::host_code::State::Empty:       break;
    }
    view.code = v.code;
    view.refusedWord = v.refusedWord;
    view.untilGameEnds = v.untilGameEnds;
    view.renewBusy = v.renewBusy;
    if (v.canRenew) view.renew = [] { coop::host_code::Renew(); };
    if (v.canRetry) view.retry = [] { coop::host_code::Retry(); };
    view.openPort = v.openPort;
    SetJoinCode(view);
}

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    M::Install();
    ui::world_rules_window::Install();
    coop::host_code::changed.Add(&OnHostCodeChanged);
    coop::host_access::SetOnChanged(&OnAccessChanged);
    page_state::SetPageProbes(&PageLive, &PageShown);
    coop::skin_shown::Subscribe(&OnSkin);
    coop::session::local_grants::AddBitsObserver(&OnBits);
    // A guest's bit for a cheat button does not move with the switch, so the switch repaints the band itself.
    coop::cheats::world_cheats::AddChangeListener([](bool) { OnBits(0, 0); });
    coop::content_policy::offer::OnCanReopen(&OnCanReopenChanged);
    coop::session_ended::surfaces.Add(&OnSessionEnd);
    coop::multiplayer_menu::pauseFrame.Add(&OnPauseFrame);
    coop::rig_ready::milestones.Add(&OnMilestone);
    RegisterWatches();
}

namespace dev {

const Counts& Seen() { return g_seen; }
bool WatchesLive() { return ::ui::pause_players::WatchesLive(); }
bool PageShownNow() { return PageShown(); }
int  PageIndex() { return g_pageIndex; }
void* PlayersButton() { return detail::ButtonNow(); }
void* CardButton(int rank) { return pool::RowList().ButtonOfRank(rank); }
void* BandButton(int which) { return detail::BandButtonOf(which); }
void* ListedButton() { return detail::ListedButtonNow(); }
void* CopyButton() { return detail::CopyButtonNow(); }
void* WorldRulesButton() { return g_pageBuilt ? g_page.rulesButton : nullptr; }
void* ContentButton() { return g_pageBuilt ? g_page.contentButton : nullptr; }
bool JoinCodeIs(const std::string& code) { return detail::JoinCodeIsNow(code); }
std::wstring CountLine() { return detail::CountTextNow(); }
std::wstring DescLine() { return detail::DescNow(); }
std::wstring OwnRightsLine() { return detail::OwnRightsNow(); }
std::wstring CardMark(int rank) { return pool::CardMarkNow(rank); }
void OpenPage() { OnPlayersClicked(nullptr, nullptr); }
void PickCard(int rank) { OnCardClicked(rank); }
std::wstring SkinLine() { return detail::SkinNow(); }
bool NotHereShown() { return detail::NotHereNow(); }
bool BuildRowNow(BuildRowView& out) { return detail::BuildRowNow(out); }
void* CardPicture(int rank) { return pool::CardPictureNow(rank); }
uint16_t OpenPort() { return detail::OpenPortNow(); }
std::wstring PortLine() { return detail::PortTextNow(); }
void* PortCopyButton() { return detail::PortCopyButtonNow(); }
void* PasswordChangeButton() { return detail::PasswordChangeButtonNow(); }
void* PasswordShowButton() { return detail::PasswordShowButtonNow(); }
std::wstring PasswordLine() { return detail::PasswordTextNow(); }
std::wstring FilesLine() { return detail::FilesTextNow(); }
std::wstring BandLabel(int which) { return detail::BandLabelNow(which); }
std::wstring ReplyLine() { return detail::ReplyNow(); }
int LiveCards() { return pool::RowList().LiveEntries(); }
const EndView& LastEnd() { return g_end; }
bool BandAnyShown() { return page_state::BandAnyShown(); }
void* VolumeSlider() { return detail::VolumeSliderNow(); }
void* MuteButton() { return detail::MuteButtonNow(); }
bool SliderValue(float& out) { return detail::SliderValueNow(out); }
unsigned VolumeWrites() { return detail::VolumeWritesNow(); }
void VolumeViewNow(VolumeView& out) { detail::VolumeStateNow(out); }

void SetSynthetic(int count) {
    Validate();
    Redraw(M::SetSyntheticRows(count));
    detail::StatusRefresh();
}

bool TouchRow(int rank) {
    Validate();
    const M::Entry* e = M::At(rank);
    if (!e) return false;
    M::Entry next = *e;
    next.ping = next.ping > 190 ? 20 : next.ping + 1;
    Redraw(M::Apply(next));
    return pool::RowList().ButtonOfRank(rank) != nullptr;
}

bool ScrollList(float offset) { return pool::RowList().DevScrollTo(offset); }
std::wstring CardMic(int rank) { return pool::MicTextOfRank(rank); }

void PartsNow(Parts& out) {
    out = Parts{};
    Validate();
    if (!g_pageBuilt) return;
    out.panel = g_page.listPanel;
    out.side = g_page.details;
    out.strip = records::StripNow();
    out.cards = g_page.playing;
    out.records = records::BoxNow();
    out.list = pool::RowList().Overlay();
    out.back = g_page.backButton;
}

}  // namespace dev

}  // namespace ui::pause_players
