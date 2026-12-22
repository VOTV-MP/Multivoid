// ui/thanks_roll.cpp -- see ui/thanks_roll.h.
//
// The tree, built detached and attached with one AddChild (a slot's raw fields are read once,
// when Slate builds it, so every slot below is written before the root joins the live menu):
//
//   the game's rows container (a vertical box: our version line, "Alpha", "Build")
//     root (vertical box)
//       title
//       window (size box, the fixed frame) >
//         columns (horizontal box), one column per section, in the file's order
//           column (vertical box)
//             header (the section's title): fixed, it never moves
//             clip (size box, ClipToBounds) > roll (vertical box, the part that moves)
//               first copy, second copy (collapsed until the column is known to scroll)

#include "ui/thanks_roll.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/mod_settings_drill.h"
#include "coop/text/utf8_codec.h"
#include "coop/thanks/thanks_list.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/font_fallback.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace ui::thanks_roll {

namespace {

namespace NS = ui::native_screen;
namespace U = ue_wrap::umg;
namespace E = ue_wrap::engine;
namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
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
constexpr float kGapAboveTitle = 14.f;     // the space under the game's "Build" line
constexpr float kGapUnderTitle = 4.f;
constexpr float kSeamGap = 8.f;            // between the two copies, where the loop closes
constexpr float kHeaderGap = 3.f;          // between a column's header and its names
// The sizes of the columns, widest first: how many points under the credits block's own size the
// headers and names are set, and the gutter between columns. A build takes the first; one that
// does not fit the container takes the next.
struct Fit { int32_t ptLess; float gutter; };
constexpr Fit kFits[] = {{0, 16.f}, {0, 10.f}, {1, 10.f}, {1, 6.f}, {2, 6.f}, {3, 4.f}};
constexpr int32_t kMinPt = 6;
// What the game's own credits text block ("Founder / Head of Development: ...", bottom left of the
// menu) says of its type: the font struct (face, typeface name, size), the line height, the colour
// with its opacity, and the shadow (none, in the dump: the kit's own black shadow is overwritten
// with the game's). The roll reads them off that live widget at every build, so it follows the
// game; the colour and shadow below are the values of the game's dump, used only when the widget
// cannot be found. Every line of the roll, the title included, is set in it. The section colours
// of the data file are not used: the file keeps them for the builds that still draw them, and
// this roll ignores them.
constexpr size_t kFontBytes = 0x80;  // room for the font struct's reflected members
struct TextStyle {
    int32_t pt = 10;
    uint8_t font[kFontBytes] = {};  // the live block's reflected font members, at their own offsets
    bool    haveFont = false;
    float   lineHeight = 0.9f;
    ue_wrap::FLinearColor colour{0.5f, 0.5f, 0.5f, 0.5f};
    ue_wrap::FVector2D shadowOffset{0.f, 0.f};
    ue_wrap::FLinearColor shadowColour{0.f, 0.f, 0.f, 0.f};
};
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
TextStyle g_style;                 // read off the credits block at each build; used while building
uint64_t g_builtGeneration = 0;    // the list generation the tree was built from
uint64_t g_lastAttemptMs = 0;      // one build attempt a second while one is failing
int  g_failures = 0;               // failed builds for this menu and list
bool g_settled = false;            // nothing more to do for this menu and list
constexpr int kMaxBuildAttempts = 5;
constexpr int kMaxMeasureTries = 600;  // about five seconds of menu ticks
std::chrono::steady_clock::time_point g_rollStart;
bool g_hidden = false;             // ui.hide_thanks, as the row last told it
bool g_collapsed = false;          // the roll is put away for it: the standing root was collapsed

std::wstring Wide(const std::string& utf8) {
    return coop::text::FromUtf8Lossy(utf8.data(), utf8.size());  // the list's parser refused ill-formed text
}

// The headings this catalogue knows, marked where the template extractor reads them; the lookups below are by the
// title the master sent, so nothing else reads this array.
constexpr const char* const kMarked[] = {
#include "thanks_msgids.inc"
};

// A heading of the list through the catalogue; one it does not know comes back as it was sent.
std::wstring Heading(const char* ctx, const std::string& title) {
    return Wide(l10n::Tc(ctx, title.c_str()));
}

// The text block's layout as the engine reflects it, resolved once from the first live credits
// block: the members of its font struct, and the line height. A member the engine does not reflect
// is said once and the roll keeps the kit's value for it (for the font struct that is the menu
// font at the credits size). The font struct is copied member by member, never as one block: its
// composite-font shared pointer is not reflected, and a raw copy would alias it with no reference.
struct BlockLayout {
    bool resolved = false;
    std::vector<R::StructFieldInfo> fontMembers;
    int32_t lineHeightOff = -1;
};
BlockLayout g_layout;

void ResolveBlockLayout(void* blockClass) {
    g_layout.resolved = true;
    void* fontStruct = R::PropertyInnerStruct(blockClass, L"Font");
    if (fontStruct) g_layout.fontMembers = R::EnumerateStructFields(fontStruct);
    if (g_layout.fontMembers.empty())
        UE_LOGW("thanks_roll: the text block's Font struct is not reflected -- the roll keeps the "
                "kit's face and typeface");
    g_layout.lineHeightOff = R::FindPropertyOffset(blockClass, L"LineHeightPercentage");
    if (g_layout.lineHeightOff < 0)
        UE_LOGW("thanks_roll: the text block's LineHeightPercentage is not reflected -- the roll "
                "keeps the kit's line height");
}

// Reads the game's credits block off the live menu. A block that is not there, is not a text
// block, or reads as no type at all leaves the dump's values and says so once.
void ReadCreditsStyle(void* menu) {
    static bool said = false;
    static R::InstanceOffset creditsOff{P::name::UiMenuCreditsTextProp};  // resolved once per menu class
    g_style = TextStyle{};
    const int32_t off = creditsOff.Of(menu);
    const auto* block = static_cast<const uint8_t*>(NS::ReadPtr(menu, off));
    void* blockClass = block ? R::ClassOf(const_cast<uint8_t*>(block)) : nullptr;
    const bool isText = blockClass && R::ClassNameOf(const_cast<uint8_t*>(block)) == P::name::TextBlockClass;
    const int32_t pt = isText ? *reinterpret_cast<const int32_t*>(block + P::off::UTextBlock_Font +
                                                                  P::off::FSlateFontInfo_Size)
                              : 0;
    if (pt < 1 || pt > 100) {
        if (!said) UE_LOGW("thanks_roll: the game's credits text block was not found -- the roll "
                           "keeps the values of the game's dump");
        said = true;
        return;
    }
    if (!g_layout.resolved) ResolveBlockLayout(blockClass);
    g_style.pt = pt;
    for (const R::StructFieldInfo& m : g_layout.fontMembers) {
        if (m.offset < 0 || m.size <= 0 || static_cast<size_t>(m.offset + m.size) > kFontBytes) continue;
        std::memcpy(g_style.font + m.offset, block + P::off::UTextBlock_Font + m.offset,
                    static_cast<size_t>(m.size));
        g_style.haveFont = true;
    }
    if (g_layout.lineHeightOff >= 0)
        g_style.lineHeight = *reinterpret_cast<const float*>(block + g_layout.lineHeightOff);
    g_style.colour = *reinterpret_cast<const ue_wrap::FLinearColor*>(block + P::off::UTextBlock_ColorAndOpacity);
    g_style.shadowOffset = *reinterpret_cast<const ue_wrap::FVector2D*>(block + P::off::UTextBlock_ShadowOffset);
    g_style.shadowColour =
        *reinterpret_cast<const ue_wrap::FLinearColor*>(block + P::off::UTextBlock_ShadowColorAndOpacity);
}

int32_t PtFor(int32_t ptLess) { return g_style.pt - ptLess < kMinPt ? kMinPt : g_style.pt - ptLess; }

// A text block of the roll in the credits block's type, at `ptLess` points under its size. Built
// as the kit builds one (native_screen AddText), but the type is written BEFORE the block joins
// its parent: UMG bakes a block's properties into Slate when it is attached.
void* AddText(void* panel, const wchar_t* text, int32_t ptLess) {
    void* block = NS::Spawn(P::name::TextBlockClass, panel);
    if (!block) return nullptr;
    const int32_t pt = PtFor(ptLess);
    U::StyleTextBlock(block, pt, g_style.colour, NS::kJustLeft);
    auto* d = static_cast<uint8_t*>(block);
    if (g_style.haveFont) {
        for (const R::StructFieldInfo& m : g_layout.fontMembers)
            if (m.offset >= 0 && m.size > 0 && static_cast<size_t>(m.offset + m.size) <= kFontBytes)
                std::memcpy(d + P::off::UTextBlock_Font + m.offset, g_style.font + m.offset,
                            static_cast<size_t>(m.size));
        *reinterpret_cast<int32_t*>(d + P::off::UTextBlock_Font + P::off::FSlateFontInfo_Size) = pt;
        // The member copy wrote the credits block's own font object: the same font with the system's faces behind it.
        ue_wrap::font_fallback::WrapFontInfo(d + P::off::UTextBlock_Font);
    }
    if (g_layout.lineHeightOff >= 0)
        *reinterpret_cast<float*>(d + g_layout.lineHeightOff) = g_style.lineHeight;
    *reinterpret_cast<ue_wrap::FVector2D*>(d + P::off::UTextBlock_ShadowOffset) = g_style.shadowOffset;
    *reinterpret_cast<ue_wrap::FLinearColor*>(d + P::off::UTextBlock_ShadowColorAndOpacity) =
        g_style.shadowColour;
    E::SetWidgetText(block, text);
    U::AddChild(panel, block);
    return block;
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

// The title above the columns. A list with none has no line, and the window takes the title's gap.
bool AddTitle(void* root, const List& list) {
    const std::wstring title = Heading("thanks title", list.title);
    if (title.empty()) return true;
    void* head = AddText(root, title.c_str(), 0);
    if (!head) return false;
    PadSlot(NS::SlotOf(head), P::off::UVerticalBoxSlot_Padding, 0.f, kGapAboveTitle, 0.f, 0.f);
    return true;
}

// One copy of a column: its section's names in order, in one text block. Each name behind a dash,
// as the game lists its own supporters; the dash is the roll's, the data file holds names and
// nothing else.
void* BuildCopy(void* roll, const Section& section) {
    void* copy = NS::Spawn(P::name::VerticalBoxClass, roll);
    if (!copy) return nullptr;
    std::wstring names;
    for (const std::string& name : section.names) {
        if (!names.empty()) names.push_back(L'\n');
        names += L"- ";
        names += Wide(name);
    }
    if (!AddText(copy, names.c_str(), kFits[g_fit].ptLess)) return nullptr;
    return copy;
}

// One section as a column: its title, fixed, and below it the clip the names roll behind. The clip
// takes the height the header leaves, so Measure can tell whether the names fit.
bool BuildColumn(void* columns, const Section& section, float padLeft, Column& out) {
    out = Column{};
    void* col = NS::Spawn(P::name::VerticalBoxClass, columns);
    if (!col) return false;
    const std::wstring title = Heading("thanks section", section.title);
    out.header = AddText(col, title.c_str(), kFits[g_fit].ptLess);
    void* clip = NS::Spawn(L"SizeBox", col);
    void* roll = clip ? NS::Spawn(P::name::VerticalBoxClass, clip) : nullptr;
    if (!out.header || !roll) return false;
    // Centred over the column, whose width is the wider of this header and its widest name line;
    // the names stay left.
    NS::SetVSlot(NS::SlotOf(out.header), 0.f, NS::kCenter, NS::kFill);
    PadSlot(NS::SlotOf(out.header), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, kHeaderGap);

    U::SetClipping(clip, 1);  // ClipToBounds: the window the roll passes behind
    out.first  = BuildCopy(roll, section);
    out.second = BuildCopy(roll, section);
    if (!out.first || !out.second) return false;
    U::AddChild(roll, out.first);
    PadSlot(U::AddChild(roll, out.second), P::off::UVerticalBoxSlot_Padding, 0.f, kSeamGap, 0.f, 0.f);
    E::SetWidgetVisibility(out.second, kCollapsed);  // shown once the column is known to scroll
    U::SetContent(clip, roll);
    NS::AddVFill(col, clip, 1.f, NS::kFill, NS::kFill);
    // As wide as its widest line or its header.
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
    void* columns = window ? NS::Spawn(L"HorizontalBox", window) : nullptr;
    if (!columns) return false;
    U::SetSizeBoxMaxWidth(window, kWindowMaxW);
    U::SetSizeBoxHeight(window, kWindowH);
    U::SetClipping(window, 1);  // ClipToBounds

    // Every section is a column, in the list's order.
    g_columns.assign(list.sections.size(), Column{});
    for (size_t i = 0; i < list.sections.size(); ++i)
        if (!BuildColumn(columns, list.sections[i], i ? kFits[g_fit].gutter : 0.f, g_columns[i]))
            return false;
    U::SetContent(window, columns);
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
                PtFor(kFits[g_fit].ptLess), want.X, have.X);
        return;
    }
    if (g_fit + 1 < kFitCount) {
        UE_LOGI("thanks_roll: fit size %d (%d pt): the columns ask %.0f units and have only %.0f -- "
                "building the next size", g_fit, PtFor(kFits[g_fit].ptLess), want.X, have.X);
        ++g_fit;
        g_rebuild = true;
        return;
    }
    UE_LOGW("thanks_roll: the columns ask %.0f units and have %.0f at the smallest size -- the last "
            "column is cut", want.X, have.X);
}

// Learn one copy's height once Slate has laid it out; a column taller than its room scrolls.
// The room is the frame less the column's header block (its measured title and the gap under it),
// in the units the desired size reports in.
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
    c.scrolling = size.Y > kWindowH - (head.Y + kHeaderGap);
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

// The row's subscriber, and its first read. A roll that was never built is built at the next tick, so the throttle is reset.
void OnHideRow() {
    g_hidden = coop::config::ResolveFlag(::coop::config_registry::rows::ui_hide_thanks);
    g_lastAttemptMs = 0;
    UE_LOGI("thanks_roll: the thanks list is %s", g_hidden ? "hidden (ui.hide_thanks)" : "shown");
}

// Applies the row, on its edges only. True while the roll is put away.
bool Hidden() {
    // Subscribed before the first read, as the config asks; a later set arrives on the game thread.
    static const bool followed = [] {
        coop::config::Subscribe(::coop::config_registry::rows::ui_hide_thanks, &OnHideRow);
        OnHideRow();
        return true;
    }();
    (void)followed;
    const bool hide = g_hidden && !coop::dev::mod_settings_drill::ThanksRollKept();
    if (hide != g_collapsed) {
        if (g_root.Alive()) E::SetWidgetVisibility(g_root.Raw(), hide ? kCollapsed : kHitTestInvisible);
        g_collapsed = hide;
    }
    return hide;
}

}  // namespace

bool IsHidden() { return g_hidden; }

std::optional<uint8_t> RootVisibility() {
    void* const root = g_root.Get();
    return root ? ue_wrap::umg::WidgetVisibility(root) : std::nullopt;
}

void OnMenuTick(void* menu, void* versionText) {
    if (!menu || !versionText) return;
    if (Hidden()) return;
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
    ReadCreditsStyle(menu);
    if (Build(container, list)) {
        UE_LOGI("thanks_roll: built under the version lines (revision %d, %zu sections, credits "
                "style: %d pt, colour %.2f %.2f %.2f %.2f)", list.revision, list.sections.size(),
                g_style.pt, g_style.colour.R, g_style.colour.G, g_style.colour.B, g_style.colour.A);
    } else if (++g_failures >= kMaxBuildAttempts) {
        g_settled = true;
        UE_LOGE("thanks_roll: build failed %d times -- no roll on this menu", g_failures);
    }
}

}  // namespace ui::thanks_roll
