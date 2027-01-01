// ui/mod_settings/mod_settings_state.cpp -- what each row of the mod's sections shows and allows, in ONE pass (ApplyStates). The
// rule is StateFor (mod_settings_detail.h), a pure function of the session's side, what the row's config declares and whether
// this player holds the right to it; this file is the only place that applies it, and the game's search box is read here
// too, so a row has exactly one writer of its visibility per pass. See ui/mod_settings/mod_settings.h. Game thread.

#include "ui/mod_settings/mod_settings.h"

#include "mod_settings_chat.h"
#include "mod_settings_detail.h"
#include "mod_settings_host_rows.h"
#include "mod_settings_part.h"
#include "mod_settings_profile.h"

#include "coop/config/config.h"
#include "coop/config/setting_words.h"
#include "coop/net/session_serial.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

namespace ui::mod_settings {
namespace detail {
namespace {

namespace CR = coop::config_registry;
namespace NS = ui::native_screen;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;

// ESlateVisibility, as the game's own search sets it on the rows it shows and hides.
constexpr uint8_t kCollapsed = 1;
constexpr uint8_t kSelfHitTestInvisible = 4;

// The areas were opened by a search, so a cleared box folds them, as the game folds its own (expandedPostSearch).
bool g_expandedBySearch = false;
// A pass is running: a widget set from inside it is not a change, and the pass does not start another.
bool g_applying = false;
uint32_t g_statePasses = 0;   // the passes run to their end
bool g_filling = false;
// Dev switches of the server arm: the state function, and the config's notice of the server rows, taken away.
bool g_devStatesOff = false;
bool g_devRowsOff = false;
// The dev red arm of the headers arm: a meter's row stands whatever its own rule says.
bool g_devMeterAlways = false;
// The session's side the server rows were last told at.
coop::config::SessionSide g_sideSeen = coop::config::SessionSide::None;

// The text of the game's search box. The box counts as empty when its text is empty or is "None" in any case: the game turns the
// text into an FName and tests it against "None" (ui_settings.cpp search()).
std::wstring SearchQuery(void* settings) {
    std::wstring text;
    void* box = NS::DonorField(settings, L"textbox_search");
    if (!calls::GetText(box, L"EditableTextBox", L"GetText", text)) {
        UE_LOGW("%s: the search box could not be read: the rows show as with an empty box", kTag);
        return {};
    }
    if (text.size() == 4 && (text[0] | 0x20) == L'n' && (text[1] | 0x20) == L'o' && (text[2] | 0x20) == L'n' && (text[3] | 0x20) == L'e')
        return {};
    return text;
}

void SetAllAreas(bool open) {
    for (int s = 0; s < kSectionCount; ++s)
        if (void* area = Sec().area[s].Get()) calls::SetBool(area, L"ExpandableArea", L"SetIsExpanded", L"IsExpanded", open);
}

// An area the page hides (no row of it stands) does not count: what nobody sees open is not folded.
bool AnyAreaExpanded() {
    for (int s = 0; s < kSectionCount; ++s) {
        if (Sec().areaVis[s] == kCollapsed + 1) continue;
        void* const area = Sec().area[s].Get();
        if (area && AreaExpanded(area)) return true;
    }
    return false;
}

// A widget property is written only when the pass found it different from what it last wrote.
void SetVisibility(void* widget, uint8_t& applied, uint8_t vis) {
    if (applied == vis + 1) return;
    E::SetWidgetVisibility(widget, vis);
    applied = static_cast<uint8_t>(vis + 1);
}

// A right that moved can change what a head line says (coop/plate_right).
void OnRightsBits(uint32_t /*serial*/, uint32_t /*bits*/) {
    if (Sec().built) ApplyStates();
}

// What is chosen on the screen for a config row, empty for a row the table does not place. A meter's rule asks it.
std::string ChosenOf(const CR::Row* row) {
    size_t n = 0;
    const Entry* entries = Entries(n);
    for (size_t i = 0; i < n; ++i)
        if (HasValue(entries[i]) && entries[i].row == row) return ChosenToken(i, entries[i]);
    return {};
}

// Whether a joined player is trusted with the row: the host has sent it, and the bits granted in THIS session hold its
// right, the cheats switch's for a row that opens or closes cheats. (With no session every bit reads true.)
bool Held(const Entry& e) {
    namespace LG = coop::session::local_grants;
    using coop::permissions::grants::Projected;
    // No right opens a rule kept outside the config to a guest: only the host has the file it is written to.
    if (!e.row) return false;
    if (!coop::config::SessionLayerHolds(e.row) || LG::AppliedSerial() != coop::net::session_serial::Current()) return false;
    const bool cheat = (CR::RowFlags(e.row) & CR::kRowGrantsCheats) != 0;
    return LG::Has(cheat ? Projected::CheatsSwitch : Projected::Rules);
}

// What the row's name says of a value that moved under a staged one: the value now, in the screen's words; else nothing.
std::string MovedTo(size_t i, const Entry& e) {
    CR::RowScope scope = CR::RowScope::Machine;
    if (!e.row || !HasStaged(i) || !CR::ScopeOf(e.row, scope) || !IsHostingScope(scope)) return {};
    const std::string live = e.read();
    if (live == StagedOver(i)) return {};
    // Nothing is said when the row already shows the words of the value now.
    namespace words = coop::config::setting_words;
    std::string now = words::Words(e.row, live);
    return now != words::Words(e.row, ChosenToken(i, e)) ? now : std::string();
}

}  // namespace

RowState ScopeState(const Entry& e, coop::config::SessionSide side) {
    CR::RowScope scope = CR::RowScope::Machine;
    if (!EntryScope(e, scope)) return {true, true};   // no scope: every side sees it
    return StateFor(side, scope, side == coop::config::SessionSide::Client && Held(e));
}

RowState StateOf(const Entry& e, coop::config::SessionSide side) {
    if (g_devStatesOff) return {true, true};
    if (e.kind == Kind::Info) {
        size_t n = 0;
        const size_t index = static_cast<size_t>(&e - Entries(n));
        return {Sec().infoShown[index], true};
    }
    if (e.kind == Kind::Meter) return {g_devMeterAlways || e.shown(&ChosenOf), true};
    if (!profile::Shows(e.row, &ChosenOf)) return {false, false};
    RowState own{true, true};
    return part::State(e, side, &ChosenOf, own) ? own : ScopeState(e, side);
}

bool RowStands(size_t i) { return Sec().vis[i] == kSelfHitTestInvisible + 1; }

void ForgetApplied() {
    Section& sec = Sec();
    std::memset(sec.vis, 0, sizeof(sec.vis));
    std::memset(sec.areaVis, 0, sizeof(sec.areaVis));
    std::memset(sec.headVis, 0, sizeof(sec.headVis));
    std::memset(sec.enabledSet, 0, sizeof(sec.enabledSet));
    for (std::string& t : sec.shownToken) t.clear();
    for (const char*& h : sec.headShown) h = nullptr;   // `everyone` and `nowShown` stay: they are what the names read
}

void FillShown(size_t i) {
    if (g_filling) return;
    size_t n = 0;
    const Entry* entries = Entries(n);
    if (i >= n || !HasValue(entries[i])) return;
    g_filling = true;
    std::string token = Sec().shownToken[i];
    if (token.empty()) token = ChosenToken(i, entries[i]);
    FillToken(i, token);
    g_filling = false;
}

uint32_t StatePasses() { return g_statePasses; }

bool ApplyStates() {
    Section& sec = Sec();
    void* const settings = sec.settings.Get();
    if (!sec.built || !settings || g_applying) return false;
    g_applying = true;
    part::PassBegins();
    // The side is read once: every row of one pass is judged against the same session.
    const coop::config::SessionSide side = coop::config::SessionLayerSide();
    const std::wstring query = SearchQuery(settings);
    const bool searching = !query.empty();
    // A row's answer depends on its label and the text only, so it stands until the text changes (a slider drag asks nothing).
    if (query != sec.filterQuery) {
        sec.filterQuery = query;
        std::fill(std::begin(sec.filterKnown), std::end(sec.filterKnown), false);
    }
    size_t n = 0;
    const Entry* entries = Entries(n);
    bool areaHasRow[kSectionCount] = {};
    bool rowStands[kSectionCount] = {};   // the same before the search has its say: what a head line asks
    bool filterFailed = false;
    for (size_t i = 0; i < n; ++i) {
        void* const row = sec.row[i].Get();
        if (!row) continue;
        const RowState st = StateOf(entries[i], side);
        if (st.why != sec.why[i]) {
            sec.why[i] = st.why;
            if (!DescribeRow(i, entries[i])) UE_LOGW("%s: the row %s's description could not be written", kTag, NameOf(entries[i]));
        }
        // A row that has just become locked or hidden shows what the config holds, unless its state keeps the staged value.
        const bool becameLocked = !st.enabled && !sec.locked[i];
        sec.locked[i] = !st.enabled;
        if (becameLocked && !st.keepStaged) {
            DropStaged(i);
            Fill(i);
        }
        // A skin row that comes back from collapsed is filled with what it holds now: the backup moves while its row is
        // hidden (a shipped skin pick writes it). Nothing is typed into a picture row.
        if (entries[i].kind == Kind::Picture && st.shown && sec.vis[i] == kCollapsed + 1) FillShown(i);
        // A state may ask for a token to be shown instead of the row's own value; the widget is filled when that changes.
        const std::string want = st.token ? st.token : "";
        if (want != sec.shownToken[i]) {
            sec.shownToken[i] = want;
            FillShown(i);
        }
        // The words beside the row's name, before the search reads it.
        CR::RowScope scope = CR::RowScope::Machine;
        const bool everyone = side == coop::config::SessionSide::Client && st.shown && HasValue(entries[i]) &&
                              entries[i].section != kCoopRules && EntryScope(entries[i], scope) &&
                              scope == CR::RowScope::Server;
        const std::string now = MovedTo(i, entries[i]);
        if (everyone != sec.everyone[i] || now != sec.nowShown[i]) {
            sec.everyone[i] = everyone;
            sec.nowShown[i] = now;
            RelabelRow(i);
            if (entries[i].kind != Kind::Text || HasStaged(i)) FillShown(i);
            sec.filterKnown[i] = false;
        }
        uint8_t vis = kCollapsed;
        if (st.shown) {
            rowStands[entries[i].section] = true;
            vis = kSelfHitTestInvisible;
            if (searching) {
                if (!sec.filterKnown[i]) {
                    bool match = true;
                    if (!calls::FilterWidget(settings, LabelOf(entries[i]).c_str(), query.c_str(), match)) filterFailed = true;
                    sec.filterMatch[i] = match;
                    sec.filterKnown[i] = true;
                }
                if (!sec.filterMatch[i]) vis = kCollapsed;
            }
        }
        SetVisibility(row, sec.vis[i], vis);
        if (vis != kCollapsed) areaHasRow[entries[i].section] = true;
        // The control and the label text stand disabled, the slot never: a disabled slot takes no hover, and the
        // description is read on hover.
        const uint8_t enabledNow = st.enabled ? 1 : 2;
        if (sec.enabledSet[i] != enabledNow) {
            U::SetWidgetEnabled(sec.ctl[i].Get(), st.enabled);
            U::SetWidgetEnabled(NS::DonorField(row, L"textv"), st.enabled);
            sec.enabledSet[i] = enabledNow;
        }
    }
    if (filterFailed) UE_LOGW("%s: the game's search test could not be called: the rows show as matching", kTag);
    // The head line of a section that has one is shown while it has words to say, else collapsed (a client's hosting
    // sections, a player who may hide their nameplate).
    size_t nSections = 0;
    const SectionInfo* sections = Sections(nSections);
    for (int s = 0; s < kSectionCount; ++s) {
        void* const head = sections[s].head ? sec.head[s].Get() : nullptr;
        if (!head) continue;
        const HeadText line = sections[s].head(side, rowStands[s]);
        SetVisibility(head, sec.headVis[s], line.msgid ? kSelfHitTestInvisible : kCollapsed);
        if (!line.msgid) sec.headShown[s] = nullptr;
        if (!line.msgid || (line.msgid == sec.headShown[s] && line.name == sec.headName[s])) continue;
        const char* words = l10n::T(line.msgid);
        char named[512];
        if (!line.name.empty() && l10n::Fmt(named, sizeof(named), words, line.name.c_str()) >= 0) words = named;
        E::SetWidgetText(head, coop::text::FromUtf8Lossy(words).c_str());
        sec.headShown[s] = line.msgid;
        sec.headName[s] = line.name;
    }
    part::PassEnds(areaHasRow);
    // An area with no visible row is collapsed, with a search text or without: so Hosting and Co-op rules leave a guest's screen.
    for (int s = 0; s < kSectionCount; ++s)
        if (void* area = sec.area[s].Get())
            SetVisibility(area, sec.areaVis[s], areaHasRow[s] ? kSelfHitTestInvisible : kCollapsed);
    g_applying = false;
    ++g_statePasses;
    return searching;
}

void OnServerRows() {
    if (g_devRowsOff) return;
    size_t n = 0;
    const Entry* entries = Entries(n);
    // What was chosen on a rule or a hosting row for one game is not sent into another: a change of the session's side
    // drops it.
    const coop::config::SessionSide side = coop::config::SessionLayerSide();
    if (side != g_sideSeen) {
        g_sideSeen = side;
        for (size_t i = 0; i < n; ++i) {
            CR::RowScope scope = CR::RowScope::Machine;
            if (!HasStaged(i) || !HasValue(entries[i]) || !EntryScope(entries[i], scope) || !IsHostingScope(scope))
                continue;
            DropStaged(i);
            UE_LOGI("%s: the staged value of %s dropped at the change of the session's side", kTag, NameOf(entries[i]));
        }
        chat_setting::DropPending();
    }
    Section& sec = Sec();
    if (!sec.built) return;
    for (size_t i = 0; i < n; ++i) {
        if (!HasValue(entries[i])) continue;
        CR::RowScope scope = CR::RowScope::Machine;
        if (!EntryScope(entries[i], scope) || !IsHostingScope(scope) || HasStaged(i)) continue;
        if (entries[i].kind == Kind::Text) {
            // The widget was filled with `textFilled` (FillToken): a value that is still that one leaves what is typed alone.
            if (sec.textSeen[i] && sec.textFilled[i] == entries[i].read()) continue;
        }
        FillShown(i);
    }
    RefreshStates();
}

void OnSearchChanged() {
    if (!Sec().built) return;
    if (ApplyStates()) {
        SetAllAreas(true);
        g_expandedBySearch = true;
    } else if (g_expandedBySearch) {
        SetAllAreas(false);
        g_expandedBySearch = false;
    }
}

void OnHideAll() {
    Section& sec = Sec();
    if (!sec.built) return;
    // On our page the press folds ours while any of them stands open, else opens them: the game's handler flips its own
    // flag for areas that are not on screen, so their state says nothing about ours.
    if (PageShown() == Page::Ours) {
        SetAllAreas(!AnyAreaExpanded());
        return;
    }
    // On the game's page its handler toggled its own areas to one state; ours take the state of one of them.
    void* const misc = NS::DonorField(sec.settings.Get(), L"EA_misc");
    if (misc) SetAllAreas(AreaExpanded(misc));
}

void SubscribeStates() {
    static bool subscribed = false;
    if (subscribed) return;
    subscribed = true;
    // The notices tell of changes from here on, so a change of side is judged from the side in force now: no row can be
    // staged before this.
    g_sideSeen = coop::config::SessionLayerSide();
    UE_LOGI("%s: the server rows are followed from the session's side %s", kTag,
            g_sideSeen == coop::config::SessionSide::Client ? "Client"
            : g_sideSeen == coop::config::SessionSide::Host ? "Host"
                                                            : "None");
    coop::config::SubscribeServerRows(&OnServerRows);
    coop::session::local_grants::AddBitsObserver(&OnRightsBits);
}

}  // namespace detail

void DevPageWritesOwnFile(bool on) { detail::host_rows::DevOwnWrite(on); }

void DevStatesOff(bool off) { detail::g_devStatesOff = off; }
void DevServerRowsOff(bool off) { detail::g_devRowsOff = off; }
void DevMeterAlways(bool on) { detail::g_devMeterAlways = on; }

bool DevRowState(const coop::config_registry::Row* row, bool& enabled, const char*& why) {
    size_t n = 0;
    const detail::Entry* entries = detail::Entries(n);
    for (size_t i = 0; i < n; ++i) {
        if (entries[i].row != row) continue;
        const detail::RowState state = detail::StateOf(entries[i], coop::config::SessionLayerSide());
        enabled = state.enabled;
        why = state.why;
        return true;
    }
    return false;
}

void RefreshStates() {
    if (Built()) detail::ApplyStates();
}

}  // namespace ui::mod_settings
