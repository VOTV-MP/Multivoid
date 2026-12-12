// ui/host_window_newgame.cpp -- see ui/host_window_newgame.h.

#include "ui/host_window_newgame.h"

#include "coop/dev/host_window_drill.h"   // the red arm that drops the chosen mode
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/host_window_rows.h"
#include "ui/native_screen.h"
#include "ui/native_text_field.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/world/game_mode.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace ui::host_window_newgame {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace HR = ui::host_window_rows;
namespace TF = ui::native_text_field;
namespace GM = ue_wrap::game_mode;

using ue_wrap::FLinearColor;
using HR::FramedRow;

constexpr float   kPillH     = 34.f;
constexpr float   kNameW     = 420.f;
constexpr int32_t kNameMax   = 32;      // code points
constexpr int     kCols      = 3;
// The name a blank field stands for: what the window always hosted before a name could be typed.
constexpr const char* kDerivedName = "Coop";

// A mode a new world can be started in: its ordinal, the donor button the game shows it with, and what it is. The
// order is the order the pills read in. Tutorial and Custom are not here: the game's tutorial button opens a tutorial
// level and the save refuses Custom, so neither starts a new world through this path.
struct Mode {
    int            ordinal;
    const wchar_t* button;   // the UButton field on ui_gamemode_C
    const char*    about;    // the mode card's text
};
constexpr Mode kModes[] = {
    {GM::kStory,     L"button_g_storyMode",
     L10N_MARK("Main campaign: story events, random events, anomalies and progression.")},
    {GM::kInfinite,  L"button_g_infinite",
     L10N_MARK("Endless mode with random events and special locations, no story ending.")},
    {GM::kSandbox,   L"button_g_sandbox",
     L10N_MARK("Sandbox: spawn menu, flight and cheats enabled (contains spoilers).")},
    {GM::kAmbient,   L"button_g_ambience",
     L10N_MARK("Ambience: calm space scanning without scary signals or random events.")},
    {GM::kHalloween, L"button_g_halloween",
     L10N_MARK("Seasonal Halloween mode: permanent night, pumpkins and spooky hazards.")},
    {GM::kSolar,     L"button_g_solar",
     L10N_MARK("Solar survival: permanent Bad Sun by day and dangerous nights.")},
};
constexpr int kModeCount = static_cast<int>(sizeof(kModes) / sizeof(kModes[0]));
static_assert(kModeCount % kCols == 0, "the pill grid has no spacer cells");

// One pill: its frame, and whether the game offers the mode (its button visible) and lets it be chosen (enabled).
struct Pill {
    FramedRow row;
    bool      offered  = false;
    bool      unlocked = false;
};

const FLinearColor kDim    = NS::Dim();
const FLinearColor kBad    = NS::Bad();
const FLinearColor kAmber  = NS::Amber();
const FLinearColor kBlack  = NS::Black();
// A mode the game shows but does not let the player choose yet: the rules list's wash for a rule another switches off.
const FLinearColor kOffFace = NS::Srgb(0x1C, 0x1C, 0x1E);
const FLinearColor kOffEdge = NS::Srgb(0x3D, 0x3D, 0x40);

TF::Field* g_name = nullptr;
Pill       g_pills[kModeCount];
void*      g_cardTitle = nullptr;
void*      g_cardDesc  = nullptr;
void*      g_reason    = nullptr;
int        g_mode      = GM::kStory;   // the ordinal chosen; the player's answer, kept across menu instances
int        g_hover     = -1;           // a pill index
std::wstring g_reasonText;             // what the reason line shows now: written only when it changes

int IndexOf(int ordinal) {
    for (int i = 0; i < kModeCount; ++i)
        if (kModes[i].ordinal == ordinal) return i;
    return -1;
}

bool Choosable(int i) { return i >= 0 && i < kModeCount && g_pills[i].row.box && g_pills[i].offered && g_pills[i].unlocked; }

void PaintPill(int i) {
    if (i < 0 || i >= kModeCount) return;
    const Pill& p = g_pills[i];
    if (!p.row.box || !p.offered) return;
    if (!p.unlocked) {
        if (p.row.face) U::SetImageTint(p.row.face, kOffFace);
        if (p.row.edge) U::SetImageTint(p.row.edge, kOffEdge);
        if (p.row.a) E::SetTextBlockColorDispatch(p.row.a, kDim);
        return;
    }
    HR::PaintRow(p.row, kModes[i].ordinal == g_mode, g_hover == i);
}

void SyncCard() {
    const int i = IndexOf(g_mode);
    const wchar_t* name = GM::Name(g_mode);
    if (g_cardTitle)
        HR::SetText(g_cardTitle, HR::Wide(l10n::T("Mode")) + L": " + (name ? name : L"?"), kAmber);
    if (g_cardDesc && i >= 0) HR::SetText(g_cardDesc, HR::Wide(l10n::T(kModes[i].about)), kDim);
}

void SetReason(const std::wstring& text) {
    if (!g_reason || text == g_reasonText) return;
    g_reasonText = text;
    HR::SetText(g_reason, text, kBad);
    E::SetWidgetVisibility(g_reason, text.empty() ? 1 : 0);
}

// A name safe as a file name: what Windows refuses in one is dropped, a name that ends in a dot or a space has them
// trimmed (the file system would drop them on its own and the slot would then be named otherwise than listed), and
// the ends lose their blanks.
std::string TidyName(const std::string& typed) {
    const std::string clean = coop::text::SanitizeUtf8(typed.data(), typed.size());
    std::string out;
    for (const char ch : clean) {
        switch (ch) {
        case '\\': case '/': case ':': case '*': case '?': case '"': case '<': case '>': case '|': continue;
        default: out.push_back(ch);
        }
    }
    const size_t first = out.find_first_not_of(" \t");
    if (first == std::string::npos) return std::string();
    out.erase(0, first);
    while (!out.empty() && (out.back() == ' ' || out.back() == '\t' || out.back() == '.')) out.pop_back();
    return out;
}

// One of the game's mode buttons as the pill shows it: shown at all, and enabled. nullopt when either read failed.
struct Reading { bool offered; bool unlocked; };
std::optional<Reading> ReadButton(void* modeScreen, const wchar_t* field) {
    void* btn = NS::DonorField(modeScreen, field);
    if (!btn) return std::nullopt;
    const std::optional<uint8_t> vis = U::WidgetVisibility(btn);
    const std::optional<bool> on = U::WidgetIsEnabled(btn);
    if (!vis || !on) return std::nullopt;
    const bool shown = *vis == 0 || *vis == 3 || *vis == 4;   // Visible, HitTestInvisible, SelfHitTestInvisible
    return Reading{shown, shown && *on};
}

void ReleaseAll() {
    TF::Release(g_name);
    g_name = nullptr;
    for (Pill& p : g_pills) p = Pill{};
    g_cardTitle = g_cardDesc = g_reason = nullptr;
    g_reasonText.clear();
    g_hover = -1;
}

}  // namespace

bool Build(void* panel) {
    NS::AddText(panel, HR::Wide(l10n::T("World name (leave empty for Coop):")).c_str(), 13, kDim, NS::kJustLeft, 0.f);

    void* nameRow = NS::Spawn(L"HorizontalBox", panel);
    if (!nameRow) return false;
    if (void* s = NS::AddVFill(panel, nameRow, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 3.f, 0.f, 6.f);
    g_name = TF::Create(nameRow, HR::Wide(kDerivedName).c_str(), kNameMax, kNameW);
    if (!g_name) return false;

    NS::AddText(panel, HR::Wide(l10n::T("Game mode:")).c_str(), 13, kDim, NS::kJustLeft, 0.f);
    void* grid = NS::Spawn(L"VerticalBox", panel);
    if (!grid) { ReleaseAll(); return false; }
    if (void* s = NS::AddVFill(panel, grid, 0.f, NS::kFill, NS::kTop))
        NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 4.f, 0.f, 4.f);

    // Every mode gets its pill, built before the screen is attached so Slate bakes the fill weights; which of them show
    // is decided by Refresh each time the window is shown.
    for (int r = 0; r < kModeCount / kCols; ++r) {
        void* row = NS::Spawn(L"HorizontalBox", grid);
        if (!row) { ReleaseAll(); return false; }
        if (void* s = NS::AddVFill(grid, row, 0.f, NS::kFill, NS::kTop))
            NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, r + 1 < kModeCount / kCols ? 4.f : 0.f);
        for (int c = 0; c < kCols; ++c) {
            const int i = r * kCols + c;
            const wchar_t* label = GM::Name(kModes[i].ordinal);
            g_pills[i].row = HR::BuildCenteredPill(row, kPillH, label ? label : L"?", 14);
            if (!g_pills[i].row.box) { ReleaseAll(); return false; }
            if (void* s = NS::AddHFill(row, g_pills[i].row.box, 1.f, NS::kFill, NS::kCenter))
                NS::SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, c + 1 < kCols ? 4.f : 0.f, 0.f);
        }
    }

    g_reason = NS::AddText(panel, L"", 13, kBad, NS::kJustLeft, 0.f);
    if (g_reason) { U::SetAutoWrapText(g_reason, true); E::SetWidgetVisibility(g_reason, 1); }

    void* card = NS::AddFramedBox(panel, kBlack, HR::kBorderPx);
    void* col  = card ? NS::Spawn(L"VerticalBox", card) : nullptr;
    if (!card || !col) { ReleaseAll(); return false; }
    if (void* s = U::AddChild(card, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kTop);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 6.f, 8.f, 6.f);
    }
    NS::AddVFill(panel, card, 1.f, NS::kFill, NS::kFill);
    g_cardTitle = NS::AddText(col, L"", 14, kAmber, NS::kJustLeft, 0.f);
    g_cardDesc  = NS::AddText(col, L"", 13, kDim, NS::kJustLeft, 0.f);
    if (g_cardDesc) U::SetAutoWrapText(g_cardDesc, true);
    SyncCard();
    return true;
}

void Forget() { ReleaseAll(); }

void BecameLive() { g_hover = -1; }

void Refresh(void* switcher) {
    void* modeScreen = switcher ? NS::SwitcherChild(switcher, L"ui_gamemode_C") : nullptr;
    bool readable = modeScreen != nullptr;
    Reading got[kModeCount] = {};
    for (int i = 0; i < kModeCount && readable; ++i) {
        // Story is the world a peer always has: it is not withheld by a button that waits on the tutorial.
        if (kModes[i].ordinal == GM::kStory) { got[i] = Reading{true, true}; continue; }
        const std::optional<Reading> r = ReadButton(modeScreen, kModes[i].button);
        if (!r) { readable = false; break; }
        got[i] = *r;
    }

    int offered = 0;
    for (int i = 0; i < kModeCount; ++i) {
        Pill& p = g_pills[i];
        const bool story = kModes[i].ordinal == GM::kStory;
        p.offered  = readable ? got[i].offered : story;
        p.unlocked = readable ? got[i].unlocked : story;
        if (p.offered) ++offered;
        if (p.row.box) E::SetWidgetVisibility(p.row.box, p.offered ? 0 : 2);   // Hidden keeps the grid's cells
    }
    if (!Choosable(IndexOf(g_mode))) g_mode = GM::kStory;

    SetReason(readable ? std::wstring()
                       : HR::Wide(l10n::T("The game's mode buttons could not be read, so only Story is offered.")));
    UE_LOGI("host_window_newgame: modes offered (%s): %d shown, chosen %s",
            readable ? "the game's buttons read" : "buttons NOT readable -- Story only", offered,
            GM::NameOrOrdinal(g_mode).c_str());
    SyncCard();
    Repaint();
}

void Tick(bool shown) {
    if (!g_name) return;
    if (shown) TF::Tick(g_name);
    else if (TF::Focused(g_name)) TF::Blur(g_name);
}

void Blur() {
    if (g_name && TF::Focused(g_name)) TF::Blur(g_name);
}

bool ConsumeEscape() { return TF::ConsumeEscape(g_name); }
bool ConsumeSubmit() { return TF::ConsumeSubmit(g_name); }

void Repaint() {
    for (int i = 0; i < kModeCount; ++i) PaintPill(i);
}

void ResolveHover(bool resolved, long hx, long hy) {
    const int prev = g_hover;
    g_hover = -1;
    if (resolved)
        for (int i = 0; i < kModeCount; ++i)
            if (Choosable(i) && NS::WidgetContains(g_pills[i].row.box, hx, hy)) { g_hover = i; break; }
    if (g_hover != prev) { PaintPill(prev); PaintPill(g_hover); }
}

bool HandleClick(long hx, long hy) {
    for (int i = 0; i < kModeCount; ++i) {
        if (!Choosable(i) || !NS::WidgetContains(g_pills[i].row.box, hx, hy)) continue;
        g_mode = kModes[i].ordinal;
        SyncCard();
        Repaint();
        return true;
    }
    return false;
}

void FillChoice(coop::session_manager::SaveChoice& c) {
    const std::string name = TidyName(g_name ? TF::Text(g_name) : std::string());
    c.newGame       = true;
    c.newName       = name.empty() ? kDerivedName : name;
    // A name nobody typed (SaveChoice::nameIsDerived): without the flag the second New Game hosted from here died on
    // "slot already exists". A typed one asks for that exact name.
    c.nameIsDerived = name.empty();
    c.mode          = static_cast<uint8_t>(g_mode);
    if (coop::dev::host_window_drill::Disabled(coop::dev::host_window_drill::Fix::ModeStory)) {
        UE_LOGW("host_window_newgame: [dev] red_mode_story -- the mode chosen is dropped for Story");
        c.mode = static_cast<uint8_t>(GM::kStory);
    }
}

int Mode() { return g_mode; }

void* PillBox(int ordinal) {
    const int i = IndexOf(ordinal);
    return i < 0 ? nullptr : g_pills[i].row.box;
}

bool FirstClickableNonStory(int& ordinal) {
    for (int i = 0; i < kModeCount; ++i) {
        if (kModes[i].ordinal == GM::kStory || !Choosable(i)) continue;
        ordinal = kModes[i].ordinal;
        return true;
    }
    return false;
}

void ChooseForDrill(int ordinal) {
    if (IndexOf(ordinal) < 0) return;
    g_mode = ordinal;
    SyncCard();
    Repaint();
}

void SetNameForDrill(const std::string& utf8) { TF::SetText(g_name, utf8); }

}  // namespace ui::host_window_newgame
