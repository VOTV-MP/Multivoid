// coop/dev/nameplate_probe_letters_arm.cpp -- the nameplate probe's letters arm (see coop/dev/nameplate_probe.h): do the game's
// own fonts draw the letters written into them (ue_wrap/engine/font_letters)? The glyph rows again and a line per language,
// in font_ui, font_terminal and Roboto. The verdict compares each judged line with its twin in the same font: the same
// text with the box the engine draws (U+FFFD) for each letter neither that font nor the engine's fallback face behind it has,
// in a second panel off to the side.

#include "nameplate_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "harness/screenshot.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/font_letters.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdint>
#include <cstring>
#include <cwchar>

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;

constexpr int kSamplePx = 20, kLabelPx = 14;
constexpr float kLabelW = 110.f, kSampleW = 190.f;
constexpr int kColumns = 3;
constexpr const char* kColumn[kColumns] = {"font_ui", "font_terminal", "Roboto"};
constexpr int kPanelZ = 1000;
constexpr float kPanelX = 20.f, kPanelY = 20.f;
constexpr float kTwinPanelX = 8000.f;   // past the right edge of any window: the twins are measured, never seen
constexpr int kLayoutBound = 400;
constexpr int kSettleTicks = 24;   // the faces open and rasterise at the first paint
constexpr int kMenuSettleTicks = 120;   // frames the main menu stands before the panel is built

enum class Phase { Wait, Layout, Settle, Done };
Phase g_phase = Phase::Wait;
int g_waited = 0;
void* g_menu = nullptr;   // the menu widget being waited on (compared, never dereferenced)
int g_menuTicks = 0;      // frames it has stood with our button on it
bool g_rebuilt = false;   // the panels were rebuilt once after being destroyed
ue_wrap::CachedObjRef g_root;
ue_wrap::CachedObjRef g_twinRoot;
void* g_cell[kRows][kColumns] = {};
void* g_rtl[kColumns] = {};   // the mixed-direction row's cells, in the same columns
void* g_twin[kRows][kColumns] = {};   // null where a row is not judged

// Latin, then Hebrew (shin, het, qof, nun: logical order, first letter first), then Latin. Slate puts the Hebrew run right
// to left between the two Latin letters: A, then nun qof het shin read from the left, then B. The shot shows which it drew.
const wchar_t* const kMixed = L"A \u05E9\u05D7\u05E7\u05DF B";

// The scripts that are judged, each in the columns whose font has none of the twin's boxed letters (read off the faces'
// cmaps). No Arabic: its joined letters draw at another width than its boxes even when they are boxes (measured).
struct Judged {
    const char* script;
    const wchar_t* twin;
    bool in[kColumns];
};
constexpr Judged kJudged[] = {
    {"Greek", L"\u03A0\u03B1\uFFFD\u03BA\u03C4\u03B7\uFFFD", {true, false, false}},
    {"Hebrew", L"\uFFFD\uFFFD\uFFFD\uFFFD", {true, false, true}},
    {"Thai", L"\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD", {true, false, true}},
    {"Devanagari", L"\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD\uFFFD", {true, true, true}},
    {"Emoji", L"\uFFFD", {true, true, true}},
};
const Judged* JudgedOf(const char* script) {
    for (const Judged& j : kJudged)
        if (std::strcmp(script, j.script) == 0) return &j;
    return nullptr;
}

// ---- the panels --------------------------------------------------------------------------------------------------------------

// A row of a label and one sample per column. `texts` is what each sample says (the script's nick, or the column's name on
// the header row, which is drawn in font_ui throughout).
bool AddRow(void* vbox, void* tree, const wchar_t* label, const wchar_t* const (&texts)[kColumns],
            void* const (&fonts)[kColumns], void* labelFont, void** outCells) {
    void* const row = NS::Spawn(L"HorizontalBox", tree);
    if (!row || !AddCell(row, tree, kLabelW, kLabelPx, label, labelFont)) return false;
    for (int f = 0; f < kColumns; ++f) {
        void* const cell = AddCell(row, tree, kSampleW, kSamplePx, texts[f], fonts[f]);
        if (!cell) return false;
        if (outCells) outCells[f] = cell;
    }
    return U::AddChild(vbox, row);
}

// A UserWidget with a widget tree of its own under `outer`, or null.
void* NewRoot(void* outer, void*& tree) {
    void* const root = NS::Spawn(P::name::UserWidgetClass, outer);
    tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    if (!tree) return nullptr;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    return root;
}

void SetTreeRoot(void* tree, void* widget) {
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = widget;
}

bool Show(void* root, float x) {
    E::SetWidgetVisibility(root, 3);   // HitTestInvisible: the panel never takes a click
    if (!E::AddWidgetToViewport(root, kPanelZ)) return false;
    U::SetPositionInViewport(root, x, kPanelY);
    return true;
}

bool BuildPanel(void* outer, void* fontUi, void* terminal, void* roboto) {
    void* tree = nullptr;
    void* twinTree = nullptr;
    void* const root = NewRoot(outer, tree);
    void* const twinRoot = NewRoot(outer, twinTree);
    if (!root || !twinRoot) return false;
    void* const border = NS::Spawn(L"Border", tree);
    void* const vbox = NS::Spawn(P::name::VerticalBoxClass, tree);
    void* const twins = NS::Spawn(P::name::VerticalBoxClass, twinTree);
    if (!border || !vbox || !twins) return false;
    SetTreeRoot(tree, border);
    SetTreeRoot(twinTree, twins);
    if (!DarkBackdrop(border) || !U::SetContent(border, vbox)) return false;
    static const wchar_t* const kHeader[kColumns] = {L"font_ui", L"font_terminal", L"Roboto"};
    void* const plain[kColumns] = {fontUi, fontUi, fontUi};
    void* const fonts[kColumns] = {fontUi, terminal, roboto};
    if (!AddRow(vbox, tree, L"script", kHeader, plain, fontUi, nullptr)) return false;
    for (int i = 0; i < kRows; ++i) {
        wchar_t name[32] = {};
        for (int c = 0; c < 31 && kScripts[i].name[c]; ++c) name[c] = static_cast<wchar_t>(kScripts[i].name[c]);
        const wchar_t* const texts[kColumns] = {kScripts[i].text, kScripts[i].text, kScripts[i].text};
        if (!AddRow(vbox, tree, name, texts, fonts, fontUi, g_cell[i])) return false;
        const Judged* const judged = JudgedOf(kScripts[i].name);
        for (int f = 0; f < kColumns; ++f) {
            g_twin[i][f] = nullptr;
            if (!judged || !judged->in[f]) continue;
            g_twin[i][f] = AddCell(twins, twinTree, kSampleW, kSamplePx, judged->twin, fonts[f]);
            if (!g_twin[i][f]) return false;
        }
    }
    const wchar_t* const mixed[kColumns] = {kMixed, kMixed, kMixed};
    if (!AddRow(vbox, tree, L"RTL mix", mixed, fonts, fontUi, g_rtl)) return false;
    if (!BuildLetters(vbox, tree, twins, twinTree, fontUi, terminal, roboto)) return false;
    if (!Show(root, kPanelX)) return false;
    g_root.Set(root);
    if (!Show(twinRoot, kTwinPanelX)) return false;
    g_twinRoot.Set(twinRoot);
    return true;
}

bool Drawn() {
    ue_wrap::FVector2D sz{};
    for (int i = 0; i < kRows; ++i) {
        for (void* const cell : g_cell[i])
            if (!DrawnSize(cell, sz)) return false;
        for (void* const twin : g_twin[i])
            if (twin && !DrawnSize(twin, sz)) return false;
    }
    for (void* const cell : g_rtl)
        if (!DrawnSize(cell, sz)) return false;
    return LettersDrawn();
}

// What the text block says about shaping and direction: every member of its ShapedTextOptions struct (an override flag and
// a value for the shaping method and for the flow direction), name, offset and raw bytes, or that the property is not
// reflected. The probe only reads them: the shot says whether the Hebrew run came out right to left.
void SayShaping(void* textBlock, const char* column) {
    void* const cls = R::ClassOf(textBlock);
    const int32_t at = R::FindPropertyOffset(cls, L"ShapedTextOptions");
    void* const st = R::PropertyInnerStruct(cls, L"ShapedTextOptions");
    if (at < 0 || !st) {
        Fact("letters rtl: column=%s ShapedTextOptions is not reflected on the text block (offset=%d struct=%p)", column, at, st);
        return;
    }
    for (const R::StructFieldInfo& m : R::EnumerateStructFields(st)) {
        uint64_t raw = 0;
        const int32_t n = m.size > 0 && m.size <= static_cast<int32_t>(sizeof(raw)) ? m.size : 0;
        std::memcpy(&raw, static_cast<const uint8_t*>(textBlock) + at + m.offset, static_cast<size_t>(n));
        Fact("letters rtl: column=%s ShapedTextOptions.%ls offset=0x%X size=%d value=0x%llX", column, m.name.c_str(), m.offset,
             m.size, static_cast<unsigned long long>(raw));
    }
}

void Remove() {
    if (void* const root = g_root.Get()) E::RemoveWidgetFromViewport(root);
    if (void* const root = g_twinRoot.Get()) E::RemoveWidgetFromViewport(root);
    g_root.Reset();
    g_twinRoot.Reset();
}

// The first of the three fonts the probe draws in that the letters were not written into, or null.
const wchar_t* Unwritten() {
    for (const wchar_t* const name : {P::name::MenuFontName, P::name::TerminalFontName, P::name::FontName})
        if (!ue_wrap::font_letters::Written(name)) return name;
    return nullptr;
}

void Say() {
    LettersRead read;
    for (int i = 0; i < kRows; ++i)
        for (int f = 0; f < kColumns; ++f) JudgeLine(read, kScripts[i].name, kColumn[f], g_cell[i][f], g_twin[i][f]);
    for (int f = 0; f < kColumns; ++f) {
        ue_wrap::FVector2D sz{};
        if (!DrawnSize(g_rtl[f], sz)) {
            Fact("letters rtl: column=%s drawn=unread", kColumn[f]);
            if (!read.unread) read.unread = "RTL mix";
            continue;
        }
        Fact("letters rtl: column=%s text=Latin+Hebrew+Latin units=%zu drawn=%.0fx%.0f; the shot should show A, the four Hebrew "
             "letters right to left, B",
             kColumn[f], std::wcslen(kMixed), static_cast<double>(sz.X), static_cast<double>(sz.Y));
    }
    SayShaping(g_rtl[0], kColumn[0]);
    SayLetters(read);
    const wchar_t* const shotName = L"nameplate_probe_letters.png";
    const bool shot = harness::screenshot::CaptureNamed(shotName);
    UE_LOGW("rig: SHOT-READY nameplate_probe letters -> coop-screenshots/%ls saved=%d", shotName, shot ? 1 : 0);
    Remove();
    g_phase = Phase::Done;
    if (!shot) {
        Invalid("the screenshot of the letters panel was not saved");
        return;
    }
    const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::font_letters_off);
    if (const wchar_t* const name = off ? nullptr : Unwritten()) {
        Invalid("letters: %ls was not written (see the [font_letters] lines)", name);
        return;
    }
    if (read.unread) {
        Invalid("letters: a size on the %s line cannot be read", read.unread);
        return;
    }
    if (read.plain) {
        Fail("letters: %d of %d judged lines are as wide as the same line with boxes, the first the %s line in %s", read.boxed,
             read.judged, read.plain, read.plainFont);
        return;
    }
    Pass("letters: all %d judged lines draw at another width than with boxes, shot saved", read.judged);
}

}  // namespace

void LettersArmTick() {
    if (g_phase == Phase::Done) return;
    if (g_phase != Phase::Wait && (!g_root.Get() || !g_twinRoot.Get())) {
        Remove();
        if (g_rebuilt) {
            g_phase = Phase::Done;
            Invalid("the letters panel was destroyed again before the shot (the menu was left)");
            return;
        }
        g_rebuilt = true;
        Fact("letters: the panel was destroyed after the menu was ready; waiting for the menu again and rebuilding it once");
        g_menu = nullptr;
        g_menuTicks = 0;
        g_phase = Phase::Wait;
        return;
    }
    switch (g_phase) {
        case Phase::Wait: {
            // The main menu proper: the game's menu widget with our Join a game button on it (what the browser drills wait
            // for), the same widget for kMenuSettleTicks frames. The start screen before it moves on to this menu, and the
            // world the panel hangs off goes with it.
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            if (!menu || !coop::multiplayer_menu::IsInjectedInto(menu)) {
                g_menu = nullptr;
                g_menuTicks = 0;
                return;
            }
            if (menu != g_menu) {
                g_menu = menu;
                g_menuTicks = 0;
            }
            if (++g_menuTicks < kMenuSettleTicks) return;
            void* const fontUi = R::FindObject(P::name::MenuFontName, P::name::FontClassName);
            void* const roboto = R::FindObject(P::name::FontName, P::name::FontClassName);
            void* const outer = E::GetWorldContext();
            void* const terminal = U::FaceFont(U::FontFace::Terminal);
            if (!fontUi || !roboto || !terminal || !outer) {
                g_phase = Phase::Done;
                Invalid("a name did not resolve (font_ui=%p Roboto=%p font_terminal=%p outer=%p)", fontUi, roboto, terminal, outer);
                return;
            }
            Fact("letters: font_ui=%p Roboto=%p font_terminal=%p", fontUi, roboto, terminal);
            if (!BuildPanel(outer, fontUi, terminal, roboto)) {
                Remove();
                g_phase = Phase::Done;
                Invalid("the letters panel did not build or attach");
                return;
            }
            g_waited = 0;
            g_phase = Phase::Layout;
            return;
        }
        case Phase::Layout:
            if (Drawn()) { g_waited = 0; g_phase = Phase::Settle; return; }
            if (++g_waited >= kLayoutBound) {
                Remove();
                g_phase = Phase::Done;
                Invalid("the letters panel never reported a drawn size");
            }
            return;
        case Phase::Settle:
            if (++g_waited >= kSettleTicks) Say();
            return;
        case Phase::Done:
            return;
    }
}

}  // namespace coop::dev::nameplate_probe::detail
