// coop/dev/nameplate_probe_fallback.cpp -- the nameplate probe's fallback arm (see coop/dev/nameplate_probe.h): can a UFont
// built at run time (ue_wrap/engine/font_fallback: the base font's faces plus Windows font files named by path) draw the
// scripts that font_ui and Roboto draw as boxes? The glyph rows again, in three columns: font_ui, that font, Roboto.

#include "nameplate_probe_detail.h"

#include "harness/screenshot.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/font_fallback.h"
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
constexpr int kPanelZ = 1000;
constexpr float kPanelX = 20.f, kPanelY = 20.f;
constexpr int kLayoutBound = 400;
constexpr int kSettleTicks = 24;   // the faces open and rasterise at the first paint
constexpr int kMenuSettleTicks = 120;   // frames the main menu stands before the panel is built

enum class Phase { Wait, Layout, Settle, Done };
Phase g_phase = Phase::Wait;
int g_waited = 0;
void* g_menu = nullptr;   // the menu widget being waited on (compared, never dereferenced)
int g_menuTicks = 0;      // frames it has stood with our button on it
bool g_rebuilt = false;   // the panel was rebuilt once after being destroyed
ue_wrap::CachedObjRef g_root;
void* g_cell[kRows][3] = {};   // font_ui, the run-time font, Roboto
void* g_rtl[3] = {};           // the mixed-direction row's cells, in the same columns
bool g_rowChanged[kRows] = {};

// Latin, then Hebrew (shin, het, qof, nun: logical order, first letter first), then Latin. Slate puts the Hebrew run right
// to left between the two Latin letters: A, then nun qof het shin read from the left, then B. The shot shows which it drew.
const wchar_t* const kMixed = L"A \u05E9\u05D7\u05E7\u05DF B";

// The scripts font_fallback gives a system face (its face table): the rows whose width must change when the run-time font
// draws them where font_ui drew boxes.
constexpr const char* kCovered[] = {"Greek", "Arabic", "Hebrew", "Thai", "Devanagari", "Emoji"};
constexpr int kCoveredCount = static_cast<int>(sizeof(kCovered) / sizeof(kCovered[0]));
bool IsCovered(const char* script) {
    for (const char* const c : kCovered)
        if (std::strcmp(script, c) == 0) return true;
    return false;
}

// ---- the panel ---------------------------------------------------------------------------------------------------------------

// A row of four cells: a label, then three samples, drawn in font_ui, the run-time font and Roboto. `texts` is what each
// sample says (the script's nick, or the column's name on the header row, which is drawn in font_ui throughout).
bool AddRow(void* vbox, void* tree, const wchar_t* label, const wchar_t* const (&texts)[3], void* fontUi, void* runtime,
            void* roboto, void** outCells) {
    void* const row = NS::Spawn(L"HorizontalBox", tree);
    if (!row) return false;
    if (!AddCell(row, tree, kLabelW, kLabelPx, label, fontUi)) return false;
    void* const a = AddCell(row, tree, kSampleW, kSamplePx, texts[0], fontUi);
    void* const b = AddCell(row, tree, kSampleW, kSamplePx, texts[1], runtime);
    void* const c = AddCell(row, tree, kSampleW, kSamplePx, texts[2], roboto);
    if (!a || !b || !c || !U::AddChild(vbox, row)) return false;
    if (outCells) { outCells[0] = a; outCells[1] = b; outCells[2] = c; }
    return true;
}

bool BuildPanel(void* outer, void* fontUi, void* runtime, void* roboto, void* terminal) {
    void* const root = NS::Spawn(P::name::UserWidgetClass, outer);
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const border = tree ? NS::Spawn(L"Border", tree) : nullptr;
    void* const vbox = tree ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    if (!root || !tree || !border || !vbox) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = border;
    if (!DarkBackdrop(border) || !U::SetContent(border, vbox)) return false;
    static const wchar_t* const kHeader[3] = {L"font_ui", L"run-time", L"Roboto"};
    if (!AddRow(vbox, tree, L"script", kHeader, fontUi, fontUi, fontUi, nullptr)) return false;
    for (int i = 0; i < kRows; ++i) {
        wchar_t name[32] = {};
        for (int c = 0; c < 31 && kScripts[i].name[c]; ++c) name[c] = static_cast<wchar_t>(kScripts[i].name[c]);
        const wchar_t* const texts[3] = {kScripts[i].text, kScripts[i].text, kScripts[i].text};
        if (!AddRow(vbox, tree, name, texts, fontUi, runtime, roboto, g_cell[i])) return false;
    }
    const wchar_t* const mixed[3] = {kMixed, kMixed, kMixed};
    if (!AddRow(vbox, tree, L"RTL mix", mixed, fontUi, runtime, roboto, g_rtl)) return false;
    if (!BuildLetters(vbox, tree, fontUi, runtime, terminal)) return false;
    E::SetWidgetVisibility(root, 3);   // HitTestInvisible: the panel never takes a click
    if (!E::AddWidgetToViewport(root, kPanelZ)) return false;
    U::SetPositionInViewport(root, kPanelX, kPanelY);
    g_root.Set(root);
    return true;
}

bool Drawn() {
    for (int i = 0; i < kRows; ++i)
        for (int f = 0; f < 3; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
        }
    for (void* const cell : g_rtl) {
        ue_wrap::FVector2D sz{};
        if (!U::WidgetDesiredSize(cell, sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
    }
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
        Fact("fallback rtl: column=%s ShapedTextOptions is not reflected on the text block (offset=%d struct=%p)", column, at, st);
        return;
    }
    for (const R::StructFieldInfo& m : R::EnumerateStructFields(st)) {
        uint64_t raw = 0;
        const int32_t n = m.size > 0 && m.size <= static_cast<int32_t>(sizeof(raw)) ? m.size : 0;
        std::memcpy(&raw, static_cast<const uint8_t*>(textBlock) + at + m.offset, static_cast<size_t>(n));
        Fact("fallback rtl: column=%s ShapedTextOptions.%ls offset=0x%X size=%d value=0x%llX", column, m.name.c_str(), m.offset,
             m.size, static_cast<unsigned long long>(raw));
    }
}

void Remove() {
    if (void* const root = g_root.Get()) E::RemoveWidgetFromViewport(root);
    g_root.Reset();
}

void Say() {
    static const char* const kColumn[3] = {"font_ui", "runtime", "Roboto"};
    int unread = 0, changed = 0, coveredChanged = 0;
    bool latinDiffers = false;
    for (int i = 0; i < kRows; ++i) {
        const Script& s = kScripts[i];
        float w[3] = {};
        for (int f = 0; f < 3; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz)) { sz = {}; ++unread; }
            w[f] = sz.X;
            Fact("fallback row %d script=%s font=%s units=%zu first=U+%04X drawn=%.0fx%.0f", i, s.name, kColumn[f],
                 std::wcslen(s.text), static_cast<unsigned>(s.text[0]), static_cast<double>(sz.X), static_cast<double>(sz.Y));
        }
        g_rowChanged[i] = w[1] != w[0];
        if (g_rowChanged[i]) ++changed;
        if (std::strcmp(s.name, "Latin") == 0) latinDiffers = g_rowChanged[i];
        if (g_rowChanged[i] && IsCovered(s.name)) ++coveredChanged;
    }
    for (int f = 0; f < 3; ++f) {
        ue_wrap::FVector2D sz{};
        if (!U::WidgetDesiredSize(g_rtl[f], sz)) sz = {};
        Fact("fallback rtl: column=%s text=Latin+Hebrew+Latin units=%zu drawn=%.0fx%.0f; the shot should show A, the four Hebrew "
             "letters right to left, B",
             kColumn[f], std::wcslen(kMixed), static_cast<double>(sz.X), static_cast<double>(sz.Y));
    }
    SayShaping(g_rtl[1], kColumn[1]);
    const char* const wrongLine = SayLetters();
    const wchar_t* const shotName = L"nameplate_probe_fallback.png";
    const bool shot = harness::screenshot::CaptureNamed(shotName);
    UE_LOGW("rig: SHOT-READY nameplate_probe fallback -> coop-screenshots/%ls saved=%d", shotName, shot ? 1 : 0);
    Remove();
    g_phase = Phase::Done;
    if (!shot) {
        Invalid("the screenshot of the fallback panel was not saved");
        return;
    }
    // The font must leave the base font's own glyphs as they were (the Latin row draws at the same width in both columns),
    // and must draw something else for the scripts the base font lacks (at least one covered row changes width).
    if (latinDiffers) {
        Fail("fallback: the Latin row draws at another width in the run-time font than in font_ui (%d sizes unread)", unread);
        return;
    }
    if (wrongLine) {
        Fail("fallback: the %s line is not drawn as it should be in the run-time font (its width against font_ui's, above)",
             wrongLine);
        return;
    }
    if (coveredChanged == 0) {
        Invalid("fallback: no row of the %d covered scripts drew at another width than in font_ui (%d sizes unread)",
                kCoveredCount, unread);
        return;
    }
    Pass("fallback: Latin as before, every judged language line right, %d of the %d covered scripts and %d of %d rows draw at "
         "another width than in font_ui (%d sizes unread), shot saved",
         coveredChanged, kCoveredCount, changed, kRows, unread);
}

}  // namespace

void FallbackTick() {
    if (g_phase == Phase::Done) return;
    if (g_phase != Phase::Wait && !g_root.Get()) {
        if (g_rebuilt) {
            g_phase = Phase::Done;
            Invalid("the fallback panel was destroyed again before the shot (the menu was left)");
            return;
        }
        g_rebuilt = true;
        Fact("fallback: the panel was destroyed after the menu was ready; waiting for the menu again and rebuilding it once");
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
            Fact("fallback: font_ui=%p Roboto=%p", fontUi, roboto);
            void* const runtime = ue_wrap::font_fallback::WithSystemFallback(fontUi);
            if (!runtime) {
                g_phase = Phase::Done;
                Invalid("the run-time font did not build (see the 'font_fallback' lines)");
                return;
            }
            if (!BuildPanel(outer, fontUi, runtime, roboto, terminal)) {
                Remove();
                g_phase = Phase::Done;
                Invalid("the fallback panel did not build or attach");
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
                Invalid("the fallback panel never reported a drawn size");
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
