// ui/host_window_rules.cpp -- see ui/host_window_rules.h.

#include "ui/host_window_rules.h"

#include "l10n/l10n.h"
#include "ui/game_text.h"
#include "ui/host_window_rows.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/game_rules_pane.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ui::host_window_rules {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace sb = ue_wrap::save_browser;
namespace HR = ui::host_window_rows;
namespace GT = ui::game_text;
namespace GR = ue_wrap::game_rules;
namespace GP = ue_wrap::game_rules_pane;

using ue_wrap::FLinearColor;
using HR::FramedRow;

constexpr float kTabH       = 30.f;
constexpr float kRuleRowH   = 32.f;
constexpr float kResetH     = 26.f;
constexpr float kResetW     = 130.f;
// A minimum, like the window's other lists: the rules panel is a Fill child of the detail column.
constexpr float kRulesListH = 280.f;
constexpr int   kTabCount   = 2;
// The rules struct holds 36 members in about six categories; the cap bounds the sync loop, not the display.
constexpr int   kMaxItems   = 64;

const FLinearColor kText   = NS::Text();
const FLinearColor kAccent = NS::Accent();
const FLinearColor kAmber  = NS::Amber();
const FLinearColor kDim    = NS::Dim();
const FLinearColor kBad    = NS::Bad();
const FLinearColor kBlack  = NS::Black();
// The game's lock overlays at a tenth of their alpha over the panel: red for a rule the player's
// progress locks (img_locked), white for one another rule switched off (img_disabled).
const FLinearColor kLockFace = NS::Srgb(0x28, 0x16, 0x16);
const FLinearColor kLockEdge = NS::Srgb(0x6E, 0x35, 0x35);
const FLinearColor kOffFace  = NS::Srgb(0x1C, 0x1C, 0x1E);
const FLinearColor kOffEdge  = NS::Srgb(0x3D, 0x3D, 0x40);

// One row of the list as the player sees it: a category header, or a rule. Everything a row shows is
// in here, so two lists are compared item by item and only the rows that differ are rewritten.
struct Item {
    bool         header = false;
    int          cat = 0;           // the category (a header toggles it)
    int          rule = -1;         // a rule's index in the edited vector
    std::wstring label;
    std::wstring value;
    bool         locked = false;    // the player's progress locks it: the game's menu refuses the edit
    bool         dependent = false; // switched off by another rule
    bool         readOnly = false;  // a number: shown, not edited in this window
    bool         active = false;    // a value worth the amber: an enabled bool, an enum, a number
    // A row a click cannot change, and that Reset leaves alone.
    bool         Inert() const { return locked || dependent || readOnly; }
    bool         operator==(const Item&) const = default;
};

// The rules of one world: what the rows edit, and what that world holds now (the difference is what
// Next hands on).
struct RuleSet {
    std::vector<GR::RuleField> cur;
    std::vector<GR::RuleField> base;
    bool                       loaded = false;
    bool                       tried = false;  // asked once; a failed read is not asked again for the same world
};

void* g_overview = nullptr;   // the details panels' column: collapsed while the rules tab shows
void* g_panel    = nullptr;   // the rules panel
void* g_heading  = nullptr;
void* g_scroll   = nullptr;
FramedRow              g_tabs[kTabCount] = {};
FramedRow              g_reset{};
std::vector<FramedRow> g_rows;
std::vector<Item>      g_items;     // what g_rows[0..g_visible) show
int                    g_visible = 0;
std::wstring           g_headingText;

int  g_tab = 0;                     // 0 the overview, 1 the rules
int  g_hoverTab = -1, g_hoverItem = -1;
bool g_hoverReset = false;
Relayout g_onRelayout = nullptr;    // the owner's, kept across menu instances: the panel it measures is theirs

// New game's rules, and each save's by its slot: the edits to one survive choosing another and coming back, until the
// menu goes. A save's rules are read once, when the tab first needs them.
RuleSet                       g_new;
std::map<std::wstring, RuleSet> g_saveSets;
bool         g_wantNew = true;      // the world the rules are for: New game, or the save in g_wantSlot
std::wstring g_wantSlot;
int          g_listedDay = 0;       // the greatest savedtime.Z of the listed saves: what the game's menu weighs a day lock by
std::vector<bool> g_expanded;       // per category, the pane's order, then "Other"

// The game's layout, read once per menu instance (a failed read walks every object, so it is not retried
// until the next menu), and the lock inputs, read when the tab opens or a world's rules are read.
GP::Pane       g_pane;
bool           g_paneTried = false;
GP::LockInputs g_lock;
bool           g_profileMissing = false;   // the lock inputs could not be read: every rule is shown locked

RuleSet& Active() { return g_wantNew ? g_new : g_saveSets[g_wantSlot]; }

GR::Kind KindOf(GP::Control c) {
    return c == GP::Control::Check ? GR::Kind::Bool : c == GP::Control::Slider ? GR::Kind::Float : GR::Kind::Enum;
}

bool Differs(const GR::RuleField& a, const GR::RuleField& b) {
    if (a.kind != b.kind) return true;
    switch (a.kind) {
        case GR::Kind::Bool:  return a.bval != b.bval;
        case GR::Kind::Enum:  return a.ival != b.ival;
        case GR::Kind::Float: return std::fabs(a.fval - b.fval) > 0.001f;
    }
    return false;
}

bool Dirty(const RuleSet& rs) {
    if (!rs.loaded || rs.cur.size() != rs.base.size()) return false;
    for (size_t i = 0; i < rs.cur.size(); ++i)
        if (Differs(rs.cur[i], rs.base[i])) return true;
    return false;
}

void EnsurePane() {
    if (g_paneTried) return;
    g_paneTried = true;
    if (!GP::Read(g_pane))
        UE_LOGW("host_window_rules: the game's rules layout could not be read -- the rules are listed flat, "
                "and no rule shows its lock");
}

// The lock inputs, by the one reader the world's rules panel uses: the player's profile save, and the listed saves'
// days as the game's menu counts them. The game's slot screen has its profile, so with none every rule shows locked and says
// why: failing closed is what the game does, where an unlocked guess would offer an edit its menu would refuse.
void ReadLock() {
    g_profileMissing = !GP::ReadLockInputs(g_lock, g_listedDay);
    if (g_profileMissing)
        UE_LOGW("host_window_rules: the profile save is not up -- every rule is shown locked");
}

// Reads the rules of the world now wanted, once: New game's from the game's defaults, a save's from its
// file. Game thread; a save's read is one slot load.
void EnsureLoaded() {
    RuleSet& rs = Active();
    if (rs.tried) return;
    rs.tried = true;
    if (g_wantNew) {
        rs.loaded = GR::ReadDefaultSavedRules(rs.base);
    } else {
        rs.loaded = sb::ReadSlotRules(g_wantSlot, rs.base);
        if (!rs.loaded) UE_LOGW("host_window_rules: the rules of '%ls' could not be read", g_wantSlot.c_str());
    }
    rs.cur = rs.base;
}

// Whether the bool rule `f` needs (the game greys it while that one is off) is off in `rules`.
bool SwitchedOff(const std::vector<GR::RuleField>& rules, const GR::RuleField& f) {
    const char* need = GP::RequiredBoolOf(f.key);
    if (!need) return false;
    for (const GR::RuleField& g : rules)
        if (g.key == need) return !g.bval;
    return false;
}

Item HeaderItem(int cat, const std::string& name, bool expanded) {
    Item it;
    it.header = true;
    it.cat = cat;
    it.label = std::wstring(expanded ? L"v  " : L">  ") +
               (name.empty() ? HR::Wide(l10n::T("Rules")) : GT::Group(name));
    return it;
}

Item RuleItem(const GR::RuleField& f, int index, int cat, const GP::Row* row, bool switchedOff) {
    Item it;
    it.cat = cat;
    it.rule = index;
    it.label = L"  " + GT::Rule(row && !row->label.empty() ? row->label : f.label);
    char buf[48];
    switch (f.kind) {
        case GR::Kind::Bool:
            it.value = HR::Wide(f.bval ? l10n::T("ON") : l10n::T("OFF"));
            it.active = f.bval;
            break;
        case GR::Kind::Enum:
            if (f.valueName.empty()) { std::snprintf(buf, sizeof(buf), "#%d", f.ival); it.value = HR::Wide(buf); }
            else it.value = GT::Value(f.valueName);
            it.active = true;
            break;
        case GR::Kind::Float:
            std::snprintf(buf, sizeof(buf), "%.*f", row ? row->sliderDecimals : 2, f.fval);
            it.value = HR::Wide(buf);
            break;
    }
    // A row the game's layout does not name has no lock to read: it shows and edits as any other.
    if (f.kind == GR::Kind::Float) {
        // A number has no control here (the game's slider range is not on the pane row): drawn greyed, with no
        // hover and no amber, and Reset leaves it alone.
        it.readOnly = true;
        it.value += L"  [" + HR::Wide(l10n::T("read-only here")) + L"]";
    } else if (g_profileMissing) {
        it.locked = true;
        it.value += L"  [" + HR::Wide(l10n::T("the profile is not loaded")) + L"]";
    } else if (row && !GP::IsUnlocked(*row, g_lock)) {
        it.locked = true;
        // The reason beside the value, in the game's two kinds of lock: a day to play past, or achievements.
        std::wstring reason;
        if (row->unlockAchievements.empty()) {
            char line[48];
            l10n::Fmt(line, sizeof(line), l10n::T("locked: day %d"), row->unlockDay);
            reason = HR::Wide(line);
        } else {
            reason = HR::Wide(l10n::T("locked: achievement"));
        }
        it.value += L"  [" + reason + L"]";
    } else if (switchedOff) {
        it.dependent = true;
    }
    return it;
}

// The list for the rules being edited, in the game's categories and order. A rule of a category the
// game never shows is placed without being listed; a rule the game's pane does not place at all
// (every rule when its layout could not be read, a rule a game update added) goes last under "Other".
// `inert`, when given, is set per rule of the edited vector: true for each rule a click cannot change, listed or not.
std::vector<Item> BuildItems(const RuleSet& rs, std::vector<bool>* inert = nullptr) {
    std::vector<Item> out;
    if (!rs.loaded) return out;
    const std::vector<GR::RuleField>& rules = rs.cur;
    if (inert) inert->assign(rules.size(), true);
    const auto note = [&](const Item& it) { if (inert && it.rule >= 0) (*inert)[static_cast<size_t>(it.rule)] = it.Inert(); };

    std::vector<bool> placed(rules.size(), false);
    const int nCats = g_pane.valid ? static_cast<int>(g_pane.categories.size()) : 0;
    if (g_expanded.size() < static_cast<size_t>(nCats) + 1) g_expanded.resize(static_cast<size_t>(nCats) + 1, true);
    for (int c = 0; c < nCats; ++c) {
        const GP::Category& cat = g_pane.categories[static_cast<size_t>(c)];
        std::vector<Item> rows;
        for (const GP::Row& row : cat.rows) {
            const GR::RuleField* f = GR::NthOfKind(rules, KindOf(row.control), row.index);
            if (!f) continue;
            const int idx = static_cast<int>(f - rules.data());
            placed[static_cast<size_t>(idx)] = true;
            if (cat.hidden) continue;   // never shown, so never editable: it stays inert
            rows.push_back(RuleItem(*f, idx, c, &row, SwitchedOff(rules, *f)));
            note(rows.back());
        }
        if (cat.hidden) continue;
        const bool open = g_expanded[static_cast<size_t>(c)];
        out.push_back(HeaderItem(c, cat.name, open));
        if (open) for (Item& r : rows) out.push_back(std::move(r));
    }
    std::vector<Item> rest;
    for (size_t i = 0; i < rules.size(); ++i) {
        if (placed[i]) continue;
        rest.push_back(RuleItem(rules[i], static_cast<int>(i), nCats, nullptr, SwitchedOff(rules, rules[i])));
        note(rest.back());
    }
    if (!rest.empty()) {
        const bool open = g_expanded[static_cast<size_t>(nCats)];
        out.push_back(HeaderItem(nCats, g_pane.valid ? l10n::T("Other") : l10n::T("Rules"), open));
        if (open) for (Item& r : rest) out.push_back(std::move(r));
    }
    if (static_cast<int>(out.size()) > kMaxItems) out.resize(kMaxItems);
    return out;
}

void PaintTab(int i) {
    if (i >= 0 && i < kTabCount) HR::PaintRow(g_tabs[i], g_tab == i, g_hoverTab == i);
}
void PaintReset() { HR::PaintRow(g_reset, false, g_hoverReset); }

// One list row's skin: a header takes the accent, a locked rule the game's red wash, a dependent or read-only one the
// plain wash (and none of them lights under the pointer), an editable one the list's own hover; the value of an
// enabled one is the amber.
void PaintItem(int i) {
    if (i < 0 || i >= g_visible || i >= static_cast<int>(g_rows.size()) || i >= static_cast<int>(g_items.size())) return;
    const FramedRow& row = g_rows[static_cast<size_t>(i)];
    if (!row.box) return;
    const Item& it = g_items[static_cast<size_t>(i)];
    if (it.header) { HR::PaintRow(row, false, g_hoverItem == i, false, /*accentA=*/true); return; }
    if (it.Inert()) {
        if (row.face) U::SetImageTint(row.face, it.locked ? kLockFace : kOffFace);
        if (row.edge) U::SetImageTint(row.edge, it.locked ? kLockEdge : kOffEdge);
        if (row.a) E::SetTextBlockColorDispatch(row.a, kDim);
        if (row.b) E::SetTextBlockColorDispatch(row.b, it.locked ? kBad : kDim);
        return;
    }
    const bool hov = g_hoverItem == i;
    HR::PaintRow(row, false, hov);
    if (row.b && !hov && it.active) E::SetTextBlockColorDispatch(row.b, kAmber);
}

void WriteHeading() {
    const RuleSet& rs = Active();
    std::wstring text;
    FLinearColor col = kAccent;
    if (!rs.tried || rs.loaded) {
        text = HR::Wide(g_wantNew ? l10n::T("WORLD RULES (NEW)") : l10n::T("WORLD RULES"));
        if (Dirty(rs)) text += L"  *";
    } else {
        text = HR::Wide(l10n::T("WORLD RULES: could not be read"));
        col = kBad;
    }
    if (text == g_headingText) return;
    g_headingText = text;
    HR::SetText(g_heading, text, col);
}

// The list rows' events (ue_wrap/widget_click), defined after the click they run.
void OnItemClicked(void* widget, void* params);
void OnItemHovered(void* widget, void* params);
void OnItemUnhovered(void* widget, void* params);

// The rows follow the rules being edited: the list is built again and only the rows whose item differs
// are rewritten and repainted, so a click rewrites the one value (and a rule it switches on or off).
void Refresh() {
    std::vector<Item> next = BuildItems(Active());
    const int want = static_cast<int>(next.size());
    while (static_cast<int>(g_rows.size()) < want) {
        FramedRow row = HR::BuildFramedRow(g_scroll, kRuleRowH, 0.62f, 0.38f, 0.f, 14, 13, NS::kJustRight,
                                           NS::kListGapPx);
        // Bound as built, so a refused bind leaves a row that draws nothing and answers nothing, skipped like a failed build.
        if (row.btn && !HR::BindEvents(row.btn, &OnItemClicked, &OnItemHovered, &OnItemUnhovered)) {
            HR::Unbind(row.btn);
            UE_LOGE("host_window_rules: a rule row's events could not be bound -- the row stays empty");
            row = FramedRow{};
        }
        g_rows.push_back(row);
    }
    std::vector<Item> prev = std::move(g_items);
    g_items = std::move(next);
    g_visible = want;
    // A row that fell out of the shown range took its hover with it.
    if (g_hoverItem >= g_visible) g_hoverItem = -1;
    const int rows = static_cast<int>(g_rows.size());
    for (int i = 0; i < rows; ++i) {
        const bool live = i < want, was = i < static_cast<int>(prev.size());
        const FramedRow& row = g_rows[static_cast<size_t>(i)];
        if (!row.box) continue;
        if (live == was && (!live || prev[static_cast<size_t>(i)] == g_items[static_cast<size_t>(i)])) continue;
        if (live != was) E::SetWidgetVisibility(row.box, live ? 0 : 1);   // Visible / Collapsed
        if (!live) continue;
        const Item& it = g_items[static_cast<size_t>(i)];
        HR::SetText(row.a, it.label, it.header ? kAccent : kText);
        HR::SetText(row.b, it.value, kDim);
        PaintItem(i);
    }
    WriteHeading();
}

void SetTab(int tab) {
    g_tab = tab;
    if (g_overview) E::SetWidgetVisibility(g_overview, tab == 0 ? 0 : 1);
    if (g_panel) E::SetWidgetVisibility(g_panel, tab == 1 ? 0 : 1);
    g_hoverItem = -1;
    if (tab == 1) {
        EnsurePane();
        ReadLock();
        EnsureLoaded();
        Refresh();
    }
    for (int i = 0; i < kTabCount; ++i) PaintTab(i);
}

// A click on list row `i`: a header folds its category, a rule changes. A locked or switched-off rule
// takes the click and does nothing, as the game's disabled control does; a number is shown, not
// edited here.
void ClickItem(int i) {
    const Item it = g_items[static_cast<size_t>(i)];
    if (it.header) {
        if (static_cast<size_t>(it.cat) < g_expanded.size()) g_expanded[static_cast<size_t>(it.cat)] = !g_expanded[static_cast<size_t>(it.cat)];
        Refresh();
        return;
    }
    if (it.Inert()) return;
    RuleSet& rs = Active();
    if (it.rule < 0 || it.rule >= static_cast<int>(rs.cur.size())) return;
    GR::RuleField& rf = rs.cur[static_cast<size_t>(it.rule)];
    if (rf.kind == GR::Kind::Bool) {
        rf.bval = !rf.bval;
    } else if (rf.kind == GR::Kind::Enum) {
        // The game's own names for the values, in ordinal order; the next one after the current.
        const std::vector<GR::EnumChoice> choices = GR::EnumChoicesForRule(rf.key);
        if (choices.empty()) return;
        size_t next = 0;
        for (size_t k = 0; k < choices.size(); ++k)
            if (choices[k].value == rf.ival) { next = (k + 1) % choices.size(); break; }
        rf.ival = choices[next].value;
        rf.valueName = choices[next].name;
    } else {
        return;
    }
    Refresh();
}

// Back to what the world holds (New game: the game's defaults; a save: its own values), and only the rows a click can
// change: a locked rule, a number and a rule another has switched off are left as they are.
void ResetRules() {
    RuleSet& rs = Active();
    std::vector<bool> inert;
    BuildItems(rs, &inert);
    if (rs.loaded && rs.cur.size() == rs.base.size() && inert.size() == rs.cur.size()) {
        for (size_t i = 0; i < rs.cur.size(); ++i)
            if (!inert[i]) rs.cur[i] = rs.base[i];
        Refresh();
    }
}

int TabOf(void* widget) {
    if (!widget) return -1;
    for (int i = 0; i < kTabCount; ++i)
        if (g_tabs[i].btn == widget) return i;
    return -1;
}

// The list row whose button is `widget`, or -1. Only the shown rows answer: a collapsed row's event is stale.
int ItemOf(void* widget) {
    if (!widget) return -1;
    const int n = (std::min)(g_visible, static_cast<int>(g_rows.size()));
    for (int i = 0; i < n; ++i)
        if (g_rows[static_cast<size_t>(i)].btn == widget) return i;
    return -1;
}

void OnTabClicked(void* widget, void* /*params*/) {
    const int i = TabOf(widget);
    if (i < 0 || g_tab == i) return;
    SetTab(i);
    if (g_onRelayout) g_onRelayout();   // the panel switched: the window's fit is measured again
}

void OnTabHovered(void* widget, void* /*params*/) {
    const int i = TabOf(widget);
    if (i < 0 || i == g_hoverTab) return;
    const int prev = g_hoverTab;
    g_hoverTab = i;
    PaintTab(prev);
    PaintTab(i);
}

// An unhover clears the hover only while it is still that tab's: the next control's hover may have come first.
void OnTabUnhovered(void* widget, void* /*params*/) {
    const int i = TabOf(widget);
    if (i < 0 || i != g_hoverTab) return;
    g_hoverTab = -1;
    PaintTab(i);
}

void OnResetClicked(void* widget, void* /*params*/) {
    if (widget == g_reset.btn && g_tab == 1) ResetRules();
}

void OnResetHovered(void* widget, void* /*params*/) {
    if (widget != g_reset.btn || g_hoverReset) return;
    g_hoverReset = true;
    PaintReset();
}

void OnResetUnhovered(void* widget, void* /*params*/) {
    if (widget != g_reset.btn || !g_hoverReset) return;
    g_hoverReset = false;
    PaintReset();
}

// A locked rule, a number and a rule another has switched off take the click and do nothing, as the game's disabled control
// does (ClickItem), so their buttons stay enabled: a disabled button would grey the game's red lock wash and its reason.
void OnItemClicked(void* widget, void* /*params*/) {
    const int i = ItemOf(widget);
    if (i >= 0 && g_tab == 1 && i < static_cast<int>(g_items.size())) ClickItem(i);
}

void OnItemHovered(void* widget, void* /*params*/) {
    const int i = ItemOf(widget);
    if (i < 0 || i == g_hoverItem) return;
    const int prev = g_hoverItem;
    g_hoverItem = i;
    PaintItem(prev);
    PaintItem(i);
}

void OnItemUnhovered(void* widget, void* /*params*/) {
    const int i = ItemOf(widget);
    if (i < 0 || i != g_hoverItem) return;
    g_hoverItem = -1;
    PaintItem(i);
}

// Every event row of the panel's controls, dropped before their widgets are forgotten: a row left in the table would keep
// answering for a widget that died with its menu. Touches no engine object.
void UnbindAll() {
    for (const FramedRow& t : g_tabs) HR::Unbind(t.btn);
    HR::Unbind(g_reset.btn);
    for (const FramedRow& r : g_rows) HR::Unbind(r.btn);
}

}  // namespace

void SetRelayoutHandler(Relayout onRelayout) { g_onRelayout = onRelayout; }

void* Build(void* detailCol) {
    // The tabs, then the two things they switch between, in one column.
    void* tabRow = NS::Spawn(L"HorizontalBox", detailCol);
    if (!tabRow) return nullptr;
    if (void* s = NS::AddVFill(detailCol, tabRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 8.f);
    const std::wstring labels[kTabCount] = {HR::Wide(l10n::T("Overview")), HR::Wide(l10n::T("World rules"))};
    for (int i = 0; i < kTabCount; ++i) {
        g_tabs[i] = HR::BuildCenteredPill(tabRow, kTabH, labels[i].c_str(), 14);
        if (!g_tabs[i].box || !HR::BindEvents(g_tabs[i].btn, &OnTabClicked, &OnTabHovered, &OnTabUnhovered)) return nullptr;
        if (void* ts = NS::AddHFill(tabRow, g_tabs[i].box, 1.f, NS::kFill, NS::kCenter))
            NS::SetSlotPadding(ts, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, i == 0 ? 4.f : 0.f, 0.f);
    }

    g_overview = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_overview) return nullptr;
    NS::AddVFill(detailCol, g_overview, 1.f, NS::kFill, NS::kFill);

    g_panel = NS::Spawn(L"VerticalBox", detailCol);
    if (!g_panel) return nullptr;
    NS::AddVFill(detailCol, g_panel, 1.f, NS::kFill, NS::kFill);

    void* head = NS::Spawn(L"HorizontalBox", g_panel);
    if (!head) return nullptr;
    if (void* s = NS::AddVFill(g_panel, head, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 4.f);
    g_heading = NS::AddText(head, HR::Wide(l10n::T("WORLD RULES")).c_str(), 15, kAccent, NS::kJustLeft, 1.f);
    g_reset = HR::BuildCenteredPill(head, kResetH, HR::Wide(l10n::T("Reset defaults")).c_str(), 13);
    if (!g_reset.box || !HR::BindEvents(g_reset.btn, &OnResetClicked, &OnResetHovered, &OnResetUnhovered)) return nullptr;
    U::SetSizeBoxWidth(g_reset.box, kResetW);
    U::AddChild(head, g_reset.box);
    NS::SetHSlot(NS::SlotOf(g_reset.box), 0.f, NS::kRight, NS::kCenter);

    void* box = NS::Spawn(L"SizeBox", g_panel);
    void* ovl = box ? NS::AddFramedBox(box, kBlack, HR::kBorderPx) : nullptr;
    g_scroll = ovl ? NS::Spawn(L"ScrollBox", ovl) : nullptr;
    if (!box || !ovl || !g_scroll) return nullptr;
    U::SetSizeBoxHeight(box, kRulesListH);
    if (void* s = U::AddChild(ovl, g_scroll)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding,
                           NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx, NS::kNativeRingPx);
    }
    U::SetContent(box, ovl);
    NS::AddVFill(g_panel, box, 1.f, NS::kFill, NS::kFill);
    // The window opens on the overview: the rules panel starts hidden.
    E::SetWidgetVisibility(g_panel, 1);
    return g_overview;
}

void Forget() {
    UnbindAll();
    g_overview = nullptr; g_panel = nullptr; g_heading = nullptr; g_scroll = nullptr;
    for (FramedRow& t : g_tabs) t = FramedRow{};
    g_reset = FramedRow{};
    g_rows.clear();
    g_items.clear();
    g_visible = 0;
    g_headingText.clear();
    g_tab = 0;
    g_hoverTab = -1; g_hoverItem = -1; g_hoverReset = false;
    g_new = RuleSet{};
    g_saveSets.clear();
    g_listedDay = 0;
    g_wantNew = true;
    g_wantSlot.clear();
    g_expanded.clear();
    g_pane = GP::Pane{};
    g_paneTried = false;
    g_lock = GP::LockInputs{};
    g_profileMissing = false;
}

void BecameLive() {
    const int prevTab = g_hoverTab, prevItem = g_hoverItem;
    const bool prevReset = g_hoverReset;
    g_hoverTab = -1; g_hoverItem = -1; g_hoverReset = false;
    PaintTab(prevTab);
    PaintItem(prevItem);
    if (prevReset && g_tab == 1) PaintReset();
}

void Sync(const sb::SaveInfo* target) {
    g_wantNew = target == nullptr;
    g_wantSlot = target ? target->slot : std::wstring();
    // A change of world while the tab is up reads and shows the new world's rules at once; otherwise the
    // read waits for the tab (SetTab).
    if (g_tab == 1) { EnsureLoaded(); Refresh(); }
}

void NoteSaves(const std::vector<sb::SaveInfo>& saves) {
    int top = 0;
    for (const sb::SaveInfo& s : saves) {
        top = std::max(top, s.day - 1);   // SaveInfo::day is savedtime.Z + 1
        for (const sb::SaveInfo& b : s.backups) top = std::max(top, b.day - 1);
    }
    if (top == g_listedDay) return;
    g_listedDay = top;
    // The days the game's menu weighs a lock by moved (a rescan landed under the open tab): read them again, on this
    // event and no other.
    if (g_tab == 1) { ReadLock(); Refresh(); }
}

bool Shown() { return g_tab == 1; }

void Repaint() {
    for (int i = 0; i < kTabCount; ++i) PaintTab(i);
    if (g_tab != 1) return;
    PaintReset();
    for (int i = 0; i < g_visible; ++i) PaintItem(i);
}

void* TabBox(int tab) { return tab >= 0 && tab < kTabCount ? g_tabs[tab].box : nullptr; }
void* ListWidget() { return g_scroll; }
bool Loaded() { return Active().loaded; }
bool Unreadable() { const RuleSet& rs = Active(); return rs.tried && !rs.loaded; }

bool RuleNow(const std::string& key, GR::RuleField& out) {
    for (const GR::RuleField& f : Active().cur)
        if (f.key == key) { out = f; return true; }
    return false;
}

bool RuleRow(const std::string& key, void*& box) {
    const RuleSet& rs = Active();
    for (int i = 0; i < g_visible && i < static_cast<int>(g_rows.size()); ++i) {
        const Item& it = g_items[static_cast<size_t>(i)];
        if (it.header || it.Inert()) continue;
        if (it.rule < 0 || it.rule >= static_cast<int>(rs.cur.size())) continue;
        if (rs.cur[static_cast<size_t>(it.rule)].key != key) continue;
        box = g_rows[static_cast<size_t>(i)].box;
        return box != nullptr;
    }
    return false;
}

bool FirstEditableBool(std::string& key) {
    const RuleSet& rs = Active();
    for (int i = 0; i < g_visible; ++i) {
        const Item& it = g_items[static_cast<size_t>(i)];
        if (it.header || it.Inert()) continue;
        if (it.rule < 0 || it.rule >= static_cast<int>(rs.cur.size())) continue;
        if (rs.cur[static_cast<size_t>(it.rule)].kind != GR::Kind::Bool) continue;
        key = rs.cur[static_cast<size_t>(it.rule)].key;
        return true;
    }
    return false;
}

void FillChoice(const sb::SaveInfo* target, coop::session_manager::SaveChoice& c) {
    const RuleSet* found = &g_new;
    if (target) {
        const auto it = g_saveSets.find(target->slot);
        if (it == g_saveSets.end()) return;
        found = &it->second;
    }
    const RuleSet& rs = *found;
    if (!rs.loaded || rs.cur.size() != rs.base.size()) return;
    for (size_t i = 0; i < rs.cur.size(); ++i)
        if (Differs(rs.cur[i], rs.base[i])) c.gameRules.emplace_back(rs.cur[i].key, GR::SerializeRuleValue(rs.cur[i]));
}

}  // namespace ui::host_window_rules
