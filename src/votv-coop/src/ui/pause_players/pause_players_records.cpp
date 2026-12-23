// ui/pause_players/pause_players_records.cpp -- see ui/pause_players/pause_players_records.h.

#include "ui/pause_players/pause_players_records.h"

#include "coop/moderation/ban_list.h"
#include "coop/moderation/moderation.h"
#include "coop/moderation/seen_players.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/moderation_window.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_row_list.h"
#include "ui/native_screen.h"
#include "ui/native_tabs.h"
#include "ui/pause_players/pause_players.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_kit.h"
#include "ui/pause_players/pause_players_rights.h"
#include "ui/pause_players/pause_players_sizes.h"
#include "ui/pause_players/pause_players_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_state.h"

#include <ctime>
#include <cwchar>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ui::pause_players::records {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

constexpr uint8_t kShown = 0, kCollapsed = 1, kSelfHitTestInvisible = 4;
constexpr float kPanelLabelWeight = 0.4f;   // a right panel's label beside its value's 1
constexpr size_t kIdLineChars = 16;         // the player id's 32 are cut on a narrow screen: two lines, on every screen

// One row of either list.
struct Record {
    std::string id, nick, reason, address;   // UTF-8; the reason and the address are a ban's
    long long   when = 0;                    // last seen, or banned
    bool        banned = false;
};

std::vector<Record> g_seen, g_banned;
std::string         g_pick[2];       // the picked id of Seen before and of Banned
Tab                 g_tab = Tab::Playing;
void (*g_chosen)(Tab) = nullptr;

struct Widgets {
    // The box under the list's tabs.
    void* strip = nullptr;          // the tabs
    void* box = nullptr;
    void* empty = nullptr;          // the sentence over an empty list
    void* unbanBox = nullptr;
    void* unban = nullptr;
    void* banBox = nullptr;
    void* ban = nullptr;
    void* count = nullptr;
    void* note = nullptr;           // the ban file is not being written
    // The right panel.
    void* panel = nullptr;
    void* title = nullptr;
    void* seenRow = nullptr;
    void* seenValue = nullptr;
    void* bannedRow = nullptr;
    void* bannedValue = nullptr;
    void* reasonRow = nullptr;
    void* reasonValue = nullptr;
    void* addressRow = nullptr;
    void* addressValue = nullptr;
    void* idValue = nullptr;
    void* desc = nullptr;
};
Widgets g_w;

// What the widgets hold now (ui/pause_players/pause_players_cache.h).
struct Held {
    int box = -1, empty = -1, unbanBox = -1, banBox = -1, count = -1, note = -1, panel = -1;
    int seenRow = -1, bannedRow = -1, reasonRow = -1, addressRow = -1;
    int unbanOn = -1, banOn = -1;
    std::optional<std::wstring> emptyText, countText, title, seen, banned, reason, address, id, desc;
};
Held g_held;

ui::native_tabs::Tabs     g_tabs;
ui::native_row_list::List g_list;

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

std::vector<Record>& Rows() { return g_tab == Tab::Banned ? g_banned : g_seen; }
std::string& PickOfTab() { return g_pick[g_tab == Tab::Banned ? 1 : 0]; }

// Null out of range. A hidden list keeps the ranks of the tab it last showed, and a hover that ends then still paints.
const Record* At(int rank) {
    const std::vector<Record>& rows = Rows();
    return rank >= 0 && rank < static_cast<int>(rows.size()) ? &rows[static_cast<size_t>(rank)] : nullptr;
}

const Record* Picked() {
    const std::string& id = PickOfTab();
    if (id.empty()) return nullptr;
    for (const Record& r : Rows())
        if (r.id == id) return &r;
    return nullptr;
}

// "YYYY-MM-DD HH:MM" in this PC's time, "--" for no time.
std::wstring When(long long unixTime) {
    const time_t t = static_cast<time_t>(unixTime);
    tm local{};
    if (unixTime <= 0 || localtime_s(&local, &t) != 0) return L"--";
    wchar_t out[24];
    std::swprintf(out, sizeof(out) / sizeof(out[0]), L"%04d-%02d-%02d %02d:%02d", local.tm_year + 1900, local.tm_mon + 1,
                  local.tm_mday, local.tm_hour, local.tm_min);
    return out;
}

std::wstring NickOf(const Record& r) { return Wide(r.nick.empty() ? l10n::T("(no nick)") : r.nick.c_str()); }

std::wstring SubLine(const Record& r) {
    if (g_tab == Tab::Banned) return r.reason.empty() ? When(r.when) : When(r.when) + L" - " + Wide(r.reason.c_str());
    char line[128];
    const std::string when = coop::text::ToUtf8(When(r.when));
    return l10n::Fmt(line, sizeof(line), l10n::T("Last seen %s"), when.c_str()) < 0 ? When(r.when) : Wide(line);
}

// ---- the stores ------------------------------------------------------------------------------------------------------

void ReadStores() {
    std::vector<coop::ban_list::Entry> bans;
    coop::ban_list::GetSnapshot(bans);
    std::unordered_set<std::string> banIds;
    g_banned.clear();
    g_banned.reserve(bans.size());
    for (const coop::ban_list::Entry& b : bans) {
        banIds.insert(b.id);
        g_banned.push_back(Record{b.id, b.nick, b.reason, b.address, b.bannedUnix, true});
    }
    std::vector<coop::seen_players::Entry> seen;
    coop::seen_players::GetSnapshot(seen);
    g_seen.clear();
    for (const coop::seen_players::Entry& s : seen)
        if (!s.online) g_seen.push_back(Record{s.guid, s.nick, {}, {}, s.lastSeenUnix, banIds.count(s.guid) != 0});
}

void DropGonePicks() {
    const std::vector<Record>* const lists[2] = {&g_seen, &g_banned};
    for (int i = 0; i < 2; ++i) {
        bool there = false;
        for (const Record& r : *lists[i]) there = there || r.id == g_pick[i];
        if (!there) g_pick[i].clear();
    }
}

// ---- what follows the pick and the tab ----------------------------------------------------------------------------------

void PutEnabled(void* button, int& held, bool on) {
    if (held != (on ? 1 : 0) && U::SetWidgetEnabled(button, on)) held = on ? 1 : 0;
}

void RefreshCount() {
    const int n = static_cast<int>(Rows().size());
    const bool banned = g_tab == Tab::Banned;
    char text[160];
    if (banned)
        l10n::Fmt(text, sizeof(text), l10n::Tn("%d banned player", "%d banned players", static_cast<unsigned long long>(n)), n);
    else
        l10n::Fmt(text, sizeof(text), l10n::Tn("%d player seen before, not here now", "%d players seen before, not here now",
                                               static_cast<unsigned long long>(n)), n);
    cache::PutText(g_w.count, g_held.countText, Wide(text));
    cache::PutVisible(g_w.count, g_held.count, n > 0 ? kShown : kCollapsed);
    cache::PutText(g_w.empty, g_held.emptyText,
                   Wide(banned ? l10n::T("No banned players.") : l10n::T("Nobody has been here before.")));
    cache::PutVisible(g_w.empty, g_held.empty, n > 0 ? kCollapsed : kSelfHitTestInvisible);
    cache::PutVisible(g_w.note, g_held.note, banned && coop::ban_list::IsReadOnly() ? kShown : kCollapsed);
}

// The block under the player id: Seen before alone, and nothing with no pick.
void ShowRightsBlock(const Record* r) {
    rights_block::Target target;
    if (r) target = {r->id, r->nick.empty() ? l10n::T("(no nick)") : r->nick, 0};
    rights_block::Show(rights_block::Place::Record, target.id.empty() ? nullptr : &target);
}

void RefreshPanel(const Record* r) {
    cache::PutVisible(g_w.panel, g_held.panel, r ? kShown : kCollapsed);
    if (!r) {
        ShowRightsBlock(nullptr);
        return;
    }
    const bool banned = g_tab == Tab::Banned;
    cache::PutText(g_w.title, g_held.title, NickOf(*r));
    cache::PutVisible(g_w.seenRow, g_held.seenRow, banned ? kCollapsed : kShown);
    cache::PutVisible(g_w.bannedRow, g_held.bannedRow, banned ? kShown : kCollapsed);
    cache::PutVisible(g_w.reasonRow, g_held.reasonRow, banned ? kShown : kCollapsed);
    cache::PutVisible(g_w.addressRow, g_held.addressRow, banned ? kShown : kCollapsed);
    if (banned) {
        cache::PutText(g_w.bannedValue, g_held.banned, When(r->when));
        cache::PutText(g_w.reasonValue, g_held.reason, r->reason.empty() ? std::wstring(L"--") : Wide(r->reason.c_str()));
        cache::PutText(g_w.addressValue, g_held.address,
                       Wide(r->address.empty() ? l10n::T("not refused") : l10n::T("refused too")));
    } else {
        cache::PutText(g_w.seenValue, g_held.seen, When(r->when));
    }
    std::wstring id = Wide(r->id.c_str());
    if (id.size() > kIdLineChars) id.insert(kIdLineChars, 1, L'\n');
    cache::PutText(g_w.idValue, g_held.id, id);
    const char* desc = nullptr;
    if (banned) desc = l10n::T("Unban lets this player join again.");
    else if (r->banned) desc = l10n::T("This player is banned. Unban is on the Banned tab.");
    else desc = l10n::T("Ban... asks for a reason first, then refuses this player whenever they come back.");
    ShowRightsBlock(banned ? nullptr : r);
    std::wstring body = Wide(desc);
    const std::wstring note = rights_block::Note(rights_block::Place::Record);
    if (!note.empty()) body += L"\n\n" + note;
    cache::PutText(g_w.desc, g_held.desc, body);
}

// The action buttons, the lines under them and the right panel, from the tab and its pick. A button with nothing picked shows
// greyed; a banned player seen before has no Ban button.
void RefreshSelection() {
    if (!g_w.box) return;
    if (g_tab == Tab::Playing) {
        cache::PutVisible(g_w.panel, g_held.panel, kCollapsed);
        ShowRightsBlock(nullptr);
        return;
    }
    const Record* const r = Picked();
    const bool banned = g_tab == Tab::Banned;
    cache::PutVisible(g_w.unbanBox, g_held.unbanBox, banned ? kShown : kCollapsed);
    cache::PutVisible(g_w.banBox, g_held.banBox, banned || (r && r->banned) ? kCollapsed : kShown);
    PutEnabled(g_w.unban, g_held.unbanOn, r != nullptr);
    PutEnabled(g_w.ban, g_held.banOn, r != nullptr);
    RefreshCount();
    RefreshPanel(r);
}

// ---- the list --------------------------------------------------------------------------------------------------------

// What a row's widgets hold now.
struct Shown {
    int painted = -1;   // hover * 2 + picked
    int banned = -1;
    std::optional<std::wstring> nick, sub;
};

struct RowWidgets {
    void* btn = nullptr;
    Shown shown;
    void* edge = nullptr;
    void* face = nullptr;
    void* nick = nullptr;
    void* sub = nullptr;
    void* banned = nullptr;
};
std::vector<RowWidgets> g_rowWidgets;   // by the list's entry

bool MakeRow(RowWidgets& w, void* btn) {
    void* const ovl = NS::AddFramedBox(btn, NS::RowBg(), sizes::kRingPx);
    void* const hb = ovl ? NS::Spawn(L"HorizontalBox", ovl) : nullptr;
    void* const vb = hb ? NS::Spawn(L"VerticalBox", hb) : nullptr;
    if (!vb) return false;
    if (void* s = NS::AddHFill(hb, vb, 1.f, NS::kFill, NS::kCenter))
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 8.f, 0.f, 6.f, 0.f);
    w.nick = NS::AddText(vb, L"", 14, NS::Text(), NS::kJustLeft, 0.f);
    w.sub = NS::AddText(vb, L"", 12, NS::Dim(), NS::kJustLeft, 0.f);
    w.banned = NS::AddText(hb, Wide(l10n::Tc("one player", "Banned")).c_str(), 12, NS::Bad(), NS::kJustRight, 0.f);
    if (!w.nick || !w.sub || !w.banned) return false;
    U::SetClipping(w.nick, 1);   // EWidgetClipping::ClipToBounds: a long reason stays inside its row
    U::SetClipping(w.sub, 1);
    if (void* s = NS::SlotOf(w.banned)) {
        U::SetSlotAlign(s, P::off::UHorizontalBoxSlot_HAlign, P::off::UHorizontalBoxSlot_VAlign, NS::kRight, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, 10.f, 0.f);
    }
    if (void* s = U::AddChild(ovl, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 2.f, 2.f, 0.f, 2.f);
    }
    NS::FramedParts fp{};
    if (!U::WrapFlat(btn, ovl) || !NS::FramedBoxParts(ovl, fp)) return false;
    NS::WearCardBrush(fp.face);
    w.btn = btn;
    w.edge = fp.edge;
    w.face = fp.face;
    return true;
}

class Records final : public ui::native_row_list::Owner {
    int Count() override { return static_cast<int>(Rows().size()); }

    bool BuildEntry(int entry, void* btn) override {
        if (entry == 0) g_rowWidgets.clear();
        RowWidgets w;
        if (!MakeRow(w, btn)) return false;
        g_rowWidgets.push_back(w);
        return true;
    }

    void Bind(int entry, int rank) override {
        const Record* const r = At(rank);
        if (!r) return;
        RowWidgets& w = g_rowWidgets[static_cast<size_t>(entry)];
        cache::PutText(w.nick, w.shown.nick, NickOf(*r));
        cache::PutText(w.sub, w.shown.sub, SubLine(*r));
        cache::PutVisible(w.banned, w.shown.banned, g_tab == Tab::Seen && r->banned ? kShown : kCollapsed);
    }

    void Paint(int entry, int rank, bool hovered) override {
        const Record* const r = At(rank);
        if (!r) return;
        RowWidgets& w = g_rowWidgets[static_cast<size_t>(entry)];
        const bool picked = r->id == PickOfTab();
        const int key = (hovered ? 2 : 0) + (picked ? 1 : 0);
        if (w.shown.painted == key) return;
        NS::ApplySelectableSkin(w.face, w.edge, hovered, picked);
        w.shown.painted = key;
    }

    std::string KeyOf(int rank) override {
        const Record* const r = At(rank);
        return r ? r->id : std::string();
    }

    void OnClick(int rank, bool /*doubled*/) override {
        if (!page_state::PageShown()) return;   // the identity check first
        const Record* const r = At(rank);
        if (!r) return;
        PickOfTab() = r->id;
        detail::ShowReply(L"");
        g_list.RepaintAll();
        RefreshSelection();
    }
};
Records g_owner;

// ---- the events ------------------------------------------------------------------------------------------------------

void OnTabClicked(void* widget, void*) {
    if (!page_state::PageShown()) return;
    const int tab = g_tabs.IndexOf(widget);
    if (tab >= 0 && g_chosen) g_chosen(static_cast<Tab>(tab));
}

void OnActionClicked(void* widget, void*) {
    if (!page_state::PageShown()) return;
    const Record* const r = Picked();
    if (!r) return;
    detail::BandClearArms();   // another press
    if (widget == g_w.ban && g_tab == Tab::Seen && !r->banned) {
        ui::moderation_window::Target t;
        t.who = r->id;
        t.nick = r->nick;
        t.address = coop::moderation::AddressStateOfRecord(r->id.c_str());
        detail::AskBan(std::move(t));
    } else if (widget == g_w.unban && g_tab == Tab::Banned) {
        detail::SubmitUnban(r->id, r->nick);
    }
}

// A wrapped text line of the records box, `above` under what stands before it.
void* BoxLine(void* box, const char* text, const ue_wrap::FLinearColor& colour) {
    void* const t = NS::AddText(box, Wide(text).c_str(), 12, colour, NS::kJustLeft, 0.f);
    if (!t) return nullptr;
    U::SetAutoWrapText(t, true);
    if (void* s = NS::SlotOf(t))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, sizes::kActionGapPx, 0.f, 0.f);
    E::SetWidgetVisibility(t, kCollapsed);
    return t;
}

}  // namespace

bool BuildStrip(void* column, void* donorBtn, void (*chosen)(Tab tab)) {
    void* const strip = NS::Spawn(L"HorizontalBox", column);
    if (!strip) return false;
    if (void* s = NS::AddVFill(column, strip, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 2.f, 0.f, 8.f);
    // In the order of Tab.
    if (!g_tabs.Build(strip, donorBtn, {Wide(l10n::T("Playing")), Wide(l10n::T("Seen before")), Wide(l10n::T("Banned"))}))
        return false;
    g_chosen = chosen;
    g_w.strip = strip;
    for (int i = 0; i < g_tabs.Count(); ++i)
        if (!WC::BindClicked(g_tabs.Button(i), &OnTabClicked)) return false;
    g_tabs.Paint(static_cast<int>(Tab::Playing));
    return true;
}

bool BuildBox(void* column, void* barDonor, void* donorBtn) {
    void* const box = NS::Spawn(L"VerticalBox", column);
    if (!box) return false;
    NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    E::SetWidgetVisibility(box, kCollapsed);

    ui::native_row_list::Spec spec;
    spec.rowH = sizes::kRecordRowH;
    spec.listH = sizes::kRecordListH;
    spec.owner = &g_owner;
    if (!g_list.Build(box, barDonor, spec)) return false;
    g_w.empty = NS::AddText(g_list.Overlay(), L"", 12, NS::Dim(), NS::kJustCenter, 0.f);
    if (!g_w.empty) return false;
    if (void* s = NS::SlotOf(g_w.empty)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kCenter, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 0.f, 24.f, 0.f, 0.f);
    }

    void* const actions = NS::Spawn(L"HorizontalBox", box);
    if (!actions) return false;
    if (void* s = NS::AddVFill(box, actions, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, sizes::kActionGapPx, 0.f, 0.f);
    g_w.unban = kit::HalfButton(actions, donorBtn, Wide(l10n::T("Unban")).c_str(), false, &g_w.unbanBox);
    g_w.ban = g_w.unban ? kit::HalfButton(actions, donorBtn, Wide(l10n::T("Ban...")).c_str(), true, &g_w.banBox) : nullptr;
    if (!g_w.ban || !WC::BindClicked(g_w.unban, &OnActionClicked) || !WC::BindClicked(g_w.ban, &OnActionClicked)) {
        UE_LOGE("pause_players: the record lists' buttons did not build or bind");
        return false;
    }
    NS::TintDanger(g_w.ban);

    g_w.count = BoxLine(box, "", NS::Text());
    g_w.note = g_w.count ? BoxLine(box, l10n::T("The ban file has entries this version cannot read, so bans made now last "
                                                "until the server stops. See the log."), NS::Amber())
                         : nullptr;
    if (!g_w.note) return false;
    g_w.box = box;
    return true;
}

bool BuildPanel(void* cell, void* donorBtn) {
    void* const size = NS::Spawn(L"SizeBox", cell);
    void* const ovl = size ? NS::AddFramedBox(size, NS::Panel(), sizes::kRingPx) : nullptr;
    void* const col = ovl ? NS::Spawn(L"VerticalBox", ovl) : nullptr;
    if (!col) return false;
    U::SetSizeBoxWidth(size, sizes::kPanelW);
    U::SetSizeBoxHeight(size, sizes::kHostPanelH);
    if (void* s = U::AddChild(ovl, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx,
                           NS::kNativeRingPx);
    }
    U::SetContent(size, ovl);
    U::AddChild(cell, size);
    E::SetWidgetVisibility(size, kCollapsed);

    void* titleFrame = nullptr;
    void* const titleHb = kit::FramedRow(col, NS::Black(), &titleFrame);
    g_w.title = titleHb ? NS::AddText(titleHb, L"", 16, NS::Text(), NS::kJustLeft, 1.f) : nullptr;
    void* idRow = nullptr;
    g_w.seenValue = kit::ValueRow(col, Wide(l10n::T("Last seen")).c_str(), &g_w.seenRow, kPanelLabelWeight);
    g_w.bannedValue = kit::ValueRow(col, Wide(l10n::Tc("one player", "Banned")).c_str(), &g_w.bannedRow, kPanelLabelWeight);
    g_w.reasonValue = kit::ValueRow(col, Wide(l10n::T("Reason")).c_str(), &g_w.reasonRow, kPanelLabelWeight);
    g_w.addressValue = kit::ValueRow(col, Wide(l10n::T("Address")).c_str(), &g_w.addressRow, kPanelLabelWeight);
    g_w.idValue = kit::ValueRow(col, Wide(l10n::T("Player id")).c_str(), &idRow, kPanelLabelWeight);
    if (!g_w.title || !g_w.seenValue || !g_w.bannedValue || !g_w.reasonValue || !g_w.addressValue || !g_w.idValue) return false;
    U::SetAutoWrapText(g_w.reasonValue, true);
    if (!rights_block::Build(rights_block::Place::Record, col, donorBtn, &RefreshSelection)) return false;

    // The description pane sits at the bottom: a spacer takes the rest of the column above it.
    if (void* const spacer = NS::Spawn(L"SizeBox", col)) NS::AddVFill(col, spacer, 1.f, NS::kFill, NS::kFill);
    void* const pane = NS::AddFramedBox(col, NS::Black(), sizes::kRingPx);
    g_w.desc = pane ? NS::AddText(pane, L"", 12, NS::Value(), NS::kJustLeft, 0.f) : nullptr;
    if (!g_w.desc) return false;
    U::SetAutoWrapText(g_w.desc, true);
    NS::SetSlotPadding(NS::SlotOf(g_w.desc), P::off::UOverlaySlot_Padding, 8.f, 8.f, 8.f, 8.f);
    NS::AddVFill(col, pane, 0.f, NS::kFill, NS::kBottom);
    g_w.panel = size;
    return true;
}

void Forget() {
    for (void* b : {g_w.unban, g_w.ban})
        if (b) WC::Unbind(b);
    g_tabs.Forget();
    g_list.Forget();
    g_rowWidgets.clear();
    rights_block::Forget(rights_block::Place::Record);
    g_w = Widgets{};
    g_held = Held{};
    g_chosen = nullptr;
    Reset();
}

void Redraw() {
    ReadStores();
    DropGonePicks();
    g_list.Refresh();
    g_list.RepaintAll();
    RefreshSelection();
}

void Show(Tab tab) {
    g_tab = tab;
    g_tabs.Paint(static_cast<int>(tab));
    if (!g_w.box) return;
    const bool record = tab != Tab::Playing;
    cache::PutVisible(g_w.box, g_held.box, record ? kSelfHitTestInvisible : kCollapsed);
    if (record) {
        if (void* const scroll = g_list.Scroll()) U::SetScrollOffset(scroll, 0.f);
        g_list.OnShown();
        g_list.Refresh();
        g_list.RepaintAll();
    }
    RefreshSelection();
}

void Reset() {
    g_tab = Tab::Playing;
    g_pick[0].clear();
    g_pick[1].clear();
    g_seen.clear();
    g_banned.clear();
}

void* StripNow() { return g_w.strip; }
void* BoxNow() { return g_w.box; }

}  // namespace ui::pause_players::records

// [dev] What the drill reads and aims at on these tabs (ui/pause_players/pause_players_dev.h).
namespace ui::pause_players::dev {
namespace {

bool OnScreen(void* widget) {
    const std::optional<uint8_t> vis = widget ? ue_wrap::umg::WidgetVisibility(widget) : std::nullopt;
    return vis && *vis != records::kCollapsed;
}

std::wstring Read(void* textBlock) {
    std::wstring out;
    ui::mod_settings::calls::GetText(textBlock, L"TextBlock", L"GetText", out);
    return out;
}

}  // namespace

void* TabButton(int tab) { return records::g_tabs.Button(tab); }

int RecordRank(const std::string& id) {
    const std::vector<records::Record>& rows = records::Rows();
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].id == id) return static_cast<int>(i);
    return -1;
}

void* RecordRow(int rank) { return records::g_list.ButtonOfRank(rank); }

bool RecordRowDraws(const std::wstring& text) {
    for (const records::RowWidgets& w : records::g_rowWidgets) {
        if (!w.btn || records::g_list.RankOfButton(w.btn) < 0) continue;
        if (Read(w.nick).find(text) != std::wstring::npos || Read(w.sub).find(text) != std::wstring::npos) return true;
    }
    return false;
}

bool RecordMarkedBanned(int rank) {
    void* const btn = records::g_list.ButtonOfRank(rank);
    for (const records::RowWidgets& w : records::g_rowWidgets)
        if (btn && w.btn == btn) return OnScreen(w.banned);
    return false;
}

void* RecordUnbanButton() { return OnScreen(records::g_w.unbanBox) ? records::g_w.unban : nullptr; }
void* RecordBanButton() { return OnScreen(records::g_w.banBox) ? records::g_w.ban : nullptr; }

bool ReadRecordPanel(RecordPanel& out) {
    out = RecordPanel{};
    if (!OnScreen(records::g_w.panel)) return false;
    out.reason = Read(records::g_w.reasonValue);
    out.address = Read(records::g_w.addressValue);
    for (const wchar_t c : Read(records::g_w.idValue))
        if (c != L'\n' && c != L'\r') out.id += c;   // the id without the line break it is drawn with
    out.idText = records::g_w.idValue;
    return true;
}

}  // namespace ui::pause_players::dev
