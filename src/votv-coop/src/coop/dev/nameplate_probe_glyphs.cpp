// coop/dev/nameplate_probe_glyphs.cpp -- the nameplate probe's glyph arm (see coop/dev/nameplate_probe.h): one row per
// script, each sample nick drawn in the game's font_ui and in Roboto, on the viewport at the main menu.

#include "nameplate_probe_detail.h"

#include "harness/screenshot.h"
#include "ui/native_screen.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdint>
#include <cwchar>

namespace coop::dev::nameplate_probe::detail {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;

void* AddCell(void* row, void* tree, float width, int px, const wchar_t* text, void* font) {
    void* const box = NS::Spawn(L"SizeBox", tree);
    void* const tb = NS::Spawn(P::name::TextBlockClass, tree);
    if (!box || !tb) return nullptr;
    U::StyleTextBlock(tb, px, NS::Text(), NS::kJustLeft);
    if (font) *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tb) + P::off::UTextBlock_Font) = font;
    E::SetWidgetText(tb, text);
    U::SetSizeBoxWidth(box, width);
    if (!U::SetContent(box, tb) || !U::AddChild(row, box)) return nullptr;
    return tb;
}

bool DarkBackdrop(void* border) {
    const ue_wrap::FLinearColor dark{0.01f, 0.01f, 0.01f, 1.f};
    return U::CallOneValue(border, L"Border", L"SetBrushColor", &dark, sizeof(dark));
}

namespace {

constexpr int kLabelPx = 14, kSamplePx = 20;
constexpr float kLabelW = 110.f, kSampleW = 190.f;
constexpr int kPanelZ = 1000;
constexpr float kPanelX = 20.f, kPanelY = 20.f;
// A panel that never reports a size is not waited on for ever; the settle is the frames the menu needs to paint it once.
constexpr int kLayoutBound = 400;
constexpr int kSettleTicks = 12;

enum class Phase { Wait, Layout, Settle, Done };
Phase g_phase = Phase::Wait;
int g_waited = 0;
ue_wrap::CachedObjRef g_root;
// Each row's two sample blocks, kept to read what they drew.
void* g_cell[kRows][2] = {};

// A row of three cells: a label, then two samples, the first in font_ui and the second in `secondFont`.
bool AddRow(void* vbox, void* tree, const wchar_t* label, const wchar_t* first, const wchar_t* second, void* fontUi,
            void* secondFont, void** outCells) {
    void* const row = NS::Spawn(L"HorizontalBox", tree);
    if (!row) return false;
    if (!AddCell(row, tree, kLabelW, kLabelPx, label, fontUi)) return false;
    void* const a = AddCell(row, tree, kSampleW, kSamplePx, first, fontUi);
    void* const b = AddCell(row, tree, kSampleW, kSamplePx, second, secondFont);
    if (!a || !b || !U::AddChild(vbox, row)) return false;
    if (outCells) { outCells[0] = a; outCells[1] = b; }
    return true;
}

bool BuildPanel(void* outer, void* fontUi, void* roboto) {
    void* const root = NS::Spawn(P::name::UserWidgetClass, outer);
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const border = tree ? NS::Spawn(L"Border", tree) : nullptr;
    void* const vbox = tree ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    if (!root || !tree || !border || !vbox) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = border;
    if (!DarkBackdrop(border) || !U::SetContent(border, vbox)) return false;
    if (!AddRow(vbox, tree, L"script", L"font_ui", L"Roboto", fontUi, fontUi, nullptr)) return false;
    for (int i = 0; i < kRows; ++i) {
        wchar_t name[32] = {};
        for (int c = 0; c < 31 && kScripts[i].name[c]; ++c) name[c] = static_cast<wchar_t>(kScripts[i].name[c]);
        if (!AddRow(vbox, tree, name, kScripts[i].text, kScripts[i].text, fontUi, roboto, g_cell[i])) return false;
    }
    E::SetWidgetVisibility(root, 3);   // HitTestInvisible: the panel never takes a click
    if (!E::AddWidgetToViewport(root, kPanelZ)) return false;
    U::SetPositionInViewport(root, kPanelX, kPanelY);
    g_root.Set(root);
    return true;
}

bool Drawn() {
    for (int i = 0; i < kRows; ++i)
        for (int f = 0; f < 2; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
        }
    return true;
}

void Remove() {
    if (void* const root = g_root.Get()) E::RemoveWidgetFromViewport(root);
    g_root.Reset();
}

void Say() {
    int unread = 0;
    for (int i = 0; i < kRows; ++i) {
        const Script& s = kScripts[i];
        for (int f = 0; f < 2; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz)) { sz = {}; ++unread; }
            Fact("glyphs row %d script=%s font=%s units=%zu first=U+%04X text=%ls drawn=%.0fx%.0f", i, s.name,
                 f == 0 ? "font_ui" : "Roboto", std::wcslen(s.text), static_cast<unsigned>(s.text[0]), s.text,
                 static_cast<double>(sz.X), static_cast<double>(sz.Y));
        }
    }
    const bool shot = harness::screenshot::CaptureNamed(L"nameplate_probe_glyphs.png");
    UE_LOGW("rig: SHOT-READY nameplate_probe glyphs -> coop-screenshots/nameplate_probe_glyphs.png saved=%d", shot ? 1 : 0);
    Remove();
    g_phase = Phase::Done;
    if (!shot) Invalid("the screenshot of the glyph panel was not saved");
    else Pass("ran: %d scripts in font_ui and Roboto, each row's drawn size logged (%d sizes unread), shot saved", kRows, unread);
}

}  // namespace

void GlyphsTick() {
    if (g_phase == Phase::Done) return;
    if (g_phase != Phase::Wait && !g_root.Get()) {
        g_phase = Phase::Done;
        Invalid("the glyph panel was destroyed before the shot (the menu was left)");
        return;
    }
    switch (g_phase) {
        case Phase::Wait: {
            if (!ue_wrap::ui_menu::GamemodeMenu()) return;   // the menu is not built yet
            void* const fontUi = R::FindObject(P::name::MenuFontName, P::name::FontClassName);
            void* const roboto = R::FindObject(P::name::FontName, P::name::FontClassName);
            void* const outer = E::GetWorldContext();
            if (!fontUi || !roboto || !outer) {
                g_phase = Phase::Done;
                Invalid("a name did not resolve (font_ui=%p Roboto=%p outer=%p)", fontUi, roboto, outer);
                return;
            }
            Fact("glyphs: font_ui=%p Roboto=%p", fontUi, roboto);
            if (!BuildPanel(outer, fontUi, roboto)) {
                Remove();
                g_phase = Phase::Done;
                Invalid("the glyph panel did not build or attach");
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
                Invalid("the glyph panel never reported a drawn size");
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
