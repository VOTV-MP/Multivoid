// ui/thanks_roll.cpp -- see ui/thanks_roll.h.
//
// The tree, built detached and attached with one AddChild (a slot's raw fields are read once,
// when Slate builds it, so every slot below is written before the root joins the live menu):
//
//   the game's rows container (a vertical box: our version line, "Alpha", "Build")
//     root (vertical box)
//       title
//       window (size box, the fixed frame) > panel (overlay): a dark backing, then
//         columns (horizontal box), one column per section, in the file's order
//           column (vertical box)
//             header (the section's title in its colour), rule (a thin line in that colour):
//               fixed, they never move
//             clip (size box, ClipToBounds) > roll (vertical box, the part that moves)
//               first copy, second copy (collapsed until the column is known to scroll)

#include "ui/thanks_roll.h"

#include "coop/text/utf8_codec.h"
#include "coop/thanks/thanks_list.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <string>
#include <vector>

namespace ui::thanks_roll {

namespace {

namespace NS = ui::native_screen;
namespace U = ue_wrap::umg;
namespace E = ue_wrap::engine;
namespace P = ue_wrap::profile;
using coop::thanks_list::List;
using coop::thanks_list::Section;

// The frame, in Slate units. The version lines end near y 210 and the band behind the game's
// title starts near 412; this height ends 12 units above it. The panel is as wide as its columns
// ask. The game gives the rows container a canvas slot 500 units wide and a vertical box never
// lays a child wider than itself, so what the columns ask must fit that width: CheckFit reads it
// back from the engine and takes the next size of kFits when it does not, rather than cut the
// last column. The bound here only stops a hostile list from asking for more than any screen.
constexpr float kWindowMaxW = 640.f;
constexpr float kWindowH = 112.f;
// The backing: the dark band the game puts behind its own title, so the names hold against a
// bright sky. The columns sit inside it by this much.
constexpr ue_wrap::FLinearColor kBacking{0.f, 0.f, 0.f, 0.45f};
constexpr float kPanelPadH = 8.f;
constexpr float kPanelPadV = 5.f;
constexpr float kGapAboveTitle = 14.f;     // the space under the game's "Build" line
constexpr float kGapUnderTitle = 4.f;
constexpr float kSeamGap = 8.f;            // between the two copies, where the loop closes
constexpr float kRuleH = 1.f;              // the line under a column's header
constexpr float kRuleGap = 3.f;            // between that line and the names
constexpr int32_t kTitlePt = 10;
// The sizes of the columns, widest first: the font of the headers and names, and the gutter
// between columns. A build takes the first; one that does not fit the container takes the next.
struct Fit { int32_t pt; float gutter; };
constexpr Fit kFits[] = {{10, 16.f}, {10, 10.f}, {9, 10.f}, {9, 6.f}, {8, 6.f}, {7, 4.f}};
constexpr int kFitCount = static_cast<int>(sizeof(kFits) / sizeof(kFits[0]));
// The game rolls its list at 3 lines a second past a window 45 lines tall; past one 6 lines tall
// that speed leaves a name on screen for 2 seconds. Half of it keeps a name readable.
constexpr float kLinesPerSecond = 1.5f;

// ESlateVisibility.
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;

struct Column {
    void* header = nullptr;  // the section's title; fixed, measured to know the room left for names
    void* roll = nullptr;    // the part that moves
    void* first = nullptr;   // the copy that is measured
    void* second = nullptr;  // the copy that closes the loop
    int   lines = 0;         // text lines in one copy
    float period = 0.f;      // one copy's height plus the seam; the offset wraps here
    bool  measured = false;
    int   measureTries = 0;  // ticks spent waiting for a layout
    bool  scrolling = false;
    int   lastUnits = -1;    // the offset last pushed to the engine
};

void* g_menu = nullptr;            // the menu instance built into (compared, never dereferenced)
ue_wrap::CachedObjRef g_root;      // our root; its children are read only while it is alive
std::vector<Column> g_columns;     // one per section; sized at a build, never in a tick
void* g_window = nullptr;          // the frame (a child of g_root: read only while it is alive)
int  g_fit = 0;                    // the index into kFits this menu and list are built at
bool g_fitDecided = false;         // CheckFit has answered for this build
int  g_fitTries = 0;               // ticks spent waiting for the window to be laid out
bool g_rebuild = false;            // CheckFit asked for the next size: build again
uint64_t g_builtGeneration = 0;    // the list generation the tree was built from
uint64_t g_lastAttemptMs = 0;      // one build attempt a second while one is failing
int  g_failures = 0;               // failed builds for this menu and list
bool g_settled = false;            // nothing more to do for this menu and list
constexpr int kMaxBuildAttempts = 5;
constexpr int kMaxMeasureTries = 600;  // about five seconds of menu ticks
std::chrono::steady_clock::time_point g_rollStart;

std::wstring Wide(const std::string& utf8) {
    return coop::text::FromUtf8Lossy(utf8.data(), utf8.size());  // the list's parser refused ill-formed text
}

ue_wrap::FLinearColor Colour(uint32_t rgb) {
    return NS::Srgb(static_cast<int>((rgb >> 16) & 0xFF), static_cast<int>((rgb >> 8) & 0xFF),
                    static_cast<int>(rgb & 0xFF));
}

void PadSlot(void* slot, size_t padOff, float l, float t, float r, float b) {
    if (slot) NS::SetSlotPadding(slot, padOff, l, t, r, b);
}

// The rows container the game's version label sits in: the label's row, then the row's parent.
void* RowsContainer(void* versionText) {
    const int32_t parentOff = static_cast<int32_t>(P::off::UPanelSlot_Parent);
    void* row = NS::ReadPtr(NS::SlotOf(versionText), parentOff);
    return row ? NS::ReadPtr(NS::SlotOf(row), parentOff) : nullptr;
}

// The title above the columns, in the amber of the game's own "Patrons Tier III" header across the
// screen. A list with none has no line, and the window takes the title's gap.
bool AddTitle(void* root, const List& list) {
    const std::wstring title = Wide(list.title);
    if (title.empty()) return true;
    void* head = NS::AddText(root, title.c_str(), kTitlePt, NS::Amber(), NS::kJustLeft, 0.f);
    if (!head) return false;
    PadSlot(NS::SlotOf(head), P::off::UVerticalBoxSlot_Padding, 0.f, kGapAboveTitle, 0.f, 0.f);
    return true;
}

// One copy of a column: its section's names in order, in one text block in the section's colour.
// Each name behind a dash, as the game lists its own supporters; the dash is the roll's, the data
// file holds names and nothing else.
void* BuildCopy(void* roll, const Section& section) {
    void* copy = NS::Spawn(P::name::VerticalBoxClass, roll);
    if (!copy) return nullptr;
    std::wstring names;
    for (const std::string& name : section.names) {
        if (!names.empty()) names.push_back(L'\n');
        names += L"- ";
        names += Wide(name);
    }
    if (!NS::AddText(copy, names.c_str(), kFits[g_fit].pt, Colour(section.rgb), NS::kJustLeft, 0.f))
        return nullptr;
    return copy;
}

// One section as a column: its title and a rule under it, fixed, and below them the clip the
// names roll behind. The clip takes the height the header leaves, so Measure can tell whether the
// names fit.
bool BuildColumn(void* columns, const Section& section, float padLeft, Column& out) {
    out = Column{};
    void* col = NS::Spawn(P::name::VerticalBoxClass, columns);
    if (!col) return false;
    const std::wstring title = Wide(section.title);
    out.header = NS::AddText(col, title.c_str(), kFits[g_fit].pt, Colour(section.rgb), NS::kJustLeft, 0.f);
    void* rule = NS::Spawn(L"SizeBox", col);
    void* line = rule ? NS::Spawn(P::name::ImageClass, rule) : nullptr;
    void* clip = NS::Spawn(L"SizeBox", col);
    void* roll = clip ? NS::Spawn(P::name::VerticalBoxClass, clip) : nullptr;
    if (!out.header || !line || !roll) return false;
    U::SetSizeBoxHeight(rule, kRuleH);
    U::SetImageTintRaw(line, Colour(section.rgb));  // an image with no resource draws its tint as a solid rect
    U::SetContent(rule, line);
    PadSlot(NS::AddVFill(col, rule, 0.f, NS::kFill, NS::kTop),
            P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, kRuleGap);

    U::SetClipping(clip, 1);  // ClipToBounds: the window the roll passes behind
    out.first  = BuildCopy(roll, section);
    out.second = BuildCopy(roll, section);
    if (!out.first || !out.second) return false;
    U::AddChild(roll, out.first);
    PadSlot(U::AddChild(roll, out.second), P::off::UVerticalBoxSlot_Padding, 0.f, kSeamGap, 0.f, 0.f);
    E::SetWidgetVisibility(out.second, kCollapsed);  // shown once the column is known to scroll
    U::SetContent(clip, roll);
    NS::AddVFill(col, clip, 1.f, NS::kFill, NS::kFill);
    // As wide as its widest line or its header, so the backing ends where the last column does.
    PadSlot(NS::AddHFill(columns, col, 0.f, NS::kFill, NS::kFill),
            P::off::UHorizontalBoxSlot_Padding, padLeft, 0.f, 0.f, 0.f);
    out.lines = static_cast<int>(section.names.size());
    out.roll = roll;
    return true;
}

// Build the whole tree detached, then attach it as the container's last row. False leaves
// nothing attached; the unattached widgets are collected with the next GC.
bool Build(void* container, const List& list) {
    void* root = NS::Spawn(P::name::VerticalBoxClass, container);
    if (!root) return false;
    E::SetWidgetVisibility(root, kHitTestInvisible);  // drawn, never a click target
    if (!AddTitle(root, list)) return false;

    void* window = NS::Spawn(L"SizeBox", root);
    void* panel = window ? NS::Spawn(L"Overlay", window) : nullptr;
    void* backing = panel ? NS::Spawn(P::name::ImageClass, panel) : nullptr;
    void* columns = backing ? NS::Spawn(L"HorizontalBox", panel) : nullptr;
    if (!columns) return false;
    U::SetSizeBoxMaxWidth(window, kWindowMaxW);
    U::SetSizeBoxHeight(window, kWindowH);
    U::SetClipping(window, 1);  // ClipToBounds
    U::SetImageTintRaw(backing, kBacking);  // an image with no resource draws its tint as a solid rect
    if (void* s = U::AddChild(panel, backing))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);

    // Every section is a column, in the list's order.
    g_columns.assign(list.sections.size(), Column{});
    for (size_t i = 0; i < list.sections.size(); ++i)
        if (!BuildColumn(columns, list.sections[i], i ? kFits[g_fit].gutter : 0.f, g_columns[i]))
            return false;
    if (void* s = U::AddChild(panel, columns)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
        PadSlot(s, P::off::UOverlaySlot_Padding, kPanelPadH, kPanelPadV, kPanelPadH, kPanelPadV);
    }
    U::SetContent(window, panel);
    PadSlot(NS::AddVFill(root, window, 0.f, NS::kLeft, NS::kTop),
            P::off::UVerticalBoxSlot_Padding, 0.f, list.title.empty() ? kGapAboveTitle : kGapUnderTitle,
            0.f, 0.f);

    if (!U::AddChild(container, root)) return false;
    g_root.Set(root);
    g_window = window;
    g_fitDecided = false;
    g_fitTries = 0;
    g_rollStart = std::chrono::steady_clock::now();
    return true;
}

// Whether the columns fit the width the container gives the roll: what the window asks of its
// parent against what it was given, once Slate has laid it out. A window given less than it asked
// for has cut its last column, so the next size of kFits is built instead. The widths are Slate
// units, the same at every screen resolution, so one answer holds for 1280x720 and 1920x1080.
void CheckFit() {
    ue_wrap::FVector2D want{}, have{};
    if (!U::WidgetDesiredSize(g_window, want) || want.X < 1.f || !U::WidgetLocalSize(g_window, have) ||
        have.X < 1.f) {
        if (++g_fitTries >= kMaxMeasureTries) {
            g_fitDecided = true;
            UE_LOGW("thanks_roll: the window was never laid out -- its fit is unknown");
        }
        return;
    }
    g_fitDecided = true;
    if (want.X <= have.X + 0.5f) {
        UE_LOGI("thanks_roll: fit size %d (%d pt): the columns ask %.0f units and have %.0f", g_fit,
                static_cast<int>(kFits[g_fit].pt), want.X, have.X);
        return;
    }
    if (g_fit + 1 < kFitCount) {
        UE_LOGI("thanks_roll: fit size %d (%d pt): the columns ask %.0f units and have only %.0f -- "
                "building the next size", g_fit, static_cast<int>(kFits[g_fit].pt), want.X, have.X);
        ++g_fit;
        g_rebuild = true;
        return;
    }
    UE_LOGW("thanks_roll: the columns ask %.0f units and have %.0f at the smallest size -- the last "
            "column is cut", want.X, have.X);
}

// Learn one copy's height once Slate has laid it out; a column taller than its room scrolls.
// The room is the frame less the panel's padding and less the column's header block (its
// measured title, the rule and the gap under it), in the units the desired size reports in.
void Measure(Column& c) {
    ue_wrap::FVector2D size{}, head{};
    if (!U::WidgetDesiredSize(c.first, size) || size.Y < 1.f ||
        !U::WidgetDesiredSize(c.header, head) || head.Y < 1.f) {
        // A layout normally lands within two ticks. One that never does must not cost an engine
        // call a tick for as long as the menu is up: the column then stays as built, standing still.
        if (++c.measureTries >= kMaxMeasureTries) {
            c.measured = true;
            UE_LOGW("thanks_roll: a column was never laid out -- it stays still");
        }
        return;
    }
    c.measured = true;
    c.period = size.Y + kSeamGap;
    c.scrolling = size.Y > kWindowH - 2.f * kPanelPadV - (head.Y + kRuleH + kRuleGap);
    if (c.scrolling) E::SetWidgetVisibility(c.second, kHitTestInvisible);
}

void Animate(Column& c, float seconds) {
    if (!c.roll) return;
    if (!c.measured) { Measure(c); return; }
    if (!c.scrolling || c.lines <= 0) return;
    const float unitsPerSecond = kLinesPerSecond * (c.period / static_cast<float>(c.lines));
    const int units = static_cast<int>(std::fmod(seconds * unitsPerSecond, c.period));
    if (units == c.lastUnits) return;  // text snaps to whole units; a smaller move draws nothing new
    c.lastUnits = units;
    U::SetRenderTranslation(c.roll, ue_wrap::FVector2D{0.f, -static_cast<float>(units)});
}

}  // namespace

void OnMenuTick(void* menu, void* versionText) {
    if (!menu || !versionText) return;
    const uint64_t generation = coop::thanks_list::Generation();
    const bool same = menu == g_menu && generation == g_builtGeneration;
    const bool current = same && !g_rebuild;  // a size that did not fit builds the roll again
    if (current && g_settled) return;  // an empty list, or a build that kept failing: nothing to drive
    const bool alive = g_root.Alive();
    if (current && alive) {
        const float seconds =
            std::chrono::duration<float>(std::chrono::steady_clock::now() - g_rollStart).count();
        for (Column& c : g_columns) Animate(c, seconds);
        if (!g_fitDecided) CheckFit();
        return;
    }
    const uint64_t now = ::GetTickCount64();
    if (now - g_lastAttemptMs < 1000) return;
    g_lastAttemptMs = now;

    void* container = RowsContainer(versionText);
    if (!container) return;
    // A replaced list rebuilds the roll: the old root leaves the container first.
    if (alive && menu == g_menu) U::RemoveChild(container, g_root.Raw());
    g_root.Reset();
    g_columns.clear();
    if (!same) g_fit = 0;  // a new menu or list starts from the widest size
    g_rebuild = false;
    if (!current) { g_failures = 0; g_settled = false; }

    List list;
    g_builtGeneration = coop::thanks_list::Copy(list);
    g_menu = menu;
    if (list.sections.empty()) { g_settled = true; return; }  // no roll until the list moves
    if (Build(container, list)) {
        UE_LOGI("thanks_roll: built under the version lines (revision %d, %zu sections)",
                list.revision, list.sections.size());
    } else if (++g_failures >= kMaxBuildAttempts) {
        g_settled = true;
        UE_LOGE("thanks_roll: build failed %d times -- no roll on this menu", g_failures);
    }
}

}  // namespace ui::thanks_roll
