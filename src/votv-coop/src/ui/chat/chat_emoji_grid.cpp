// ui/chat/chat_emoji_grid.cpp -- see ui/chat/chat_emoji_grid.h.

#include "ui/chat/chat_emoji_grid.h"

#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ui::chat_emoji_grid {
namespace {

namespace NS = ui::native_screen;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace CE = ue_wrap::chat_emoji;

constexpr size_t kColumns = 8;
constexpr float kCellPx = 34.f;
constexpr float kImagePx = 28.f;
constexpr float kGapPx = 2.f;
constexpr float kPadPx = 6.f;
constexpr float kMaxHeightPx = 240.f;   // past it the cells scroll
constexpr uint8_t kVisible = 0, kCollapsed = 1, kHitTestInvisible = 3, kSelfHitTestInvisible = 4;

struct Cell {
    void* button = nullptr;
    std::string name;
};

void* g_panel = nullptr;          // game thread, as all below
void* g_name = nullptr;           // the hovered emoji's shortcode
std::vector<Cell> g_cells;
PickFn g_onPick = nullptr;
bool g_shown = false;

const Cell* Find(void* widget) {
    for (const Cell& c : g_cells)
        if (c.button == widget) return &c;
    return nullptr;
}

void OnClicked(void* widget, void*) {
    if (const Cell* const c = Find(widget)) {
        const std::string name = c->name;
        if (g_onPick) g_onPick(name);
    }
}

// The shortcode itself, as it is typed: not a sentence, so not translated.
void OnHovered(void* widget, void*) {
    const Cell* const c = Find(widget);
    if (!c || !g_name) return;
    const std::string code = ":" + c->name + ":";
    E::SetWidgetText(g_name, coop::text::FromUtf8Lossy(code.data(), code.size()).c_str());
}

void OnUnhovered(void*, void*) {
    if (g_name) E::SetWidgetText(g_name, L"");
}

bool AddCell(void* row, void* tree, const std::string& name) {
    const void* const brush = CE::BrushFor(name);
    void* const button = NS::Spawn(P::name::ButtonClass, tree);
    void* const size = NS::Spawn(L"SizeBox", tree);
    void* const image = NS::Spawn(L"Image", tree);
    if (!button || !size || !image) return false;
    U::SetSizeBoxWidth(size, kCellPx);
    U::SetSizeBoxHeight(size, kCellPx);
    if (brush) U::SetBrush(image, brush, kImagePx);
    E::SetWidgetVisibility(image, brush ? kHitTestInvisible : kCollapsed);
    U::SetContent(size, image);
    E::SetWidgetVisibility(size, kHitTestInvisible);
    if (!U::WrapFlat(button, size)) return false;
    NS::AddHFill(row, button, 0.f, NS::kCenter, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(button), P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kGapPx, 0.f);
    if (!WC::BindClicked(button, &OnClicked)) return false;
    g_cells.push_back(Cell{button, name});
    if (!WC::BindDelegate(button, L"OnHovered", &OnHovered) || !WC::BindDelegate(button, L"OnUnhovered", &OnUnhovered))
        UE_LOGW("chat_emoji_grid: a cell's hover did not bind -- its name does not show");
    return true;
}

}  // namespace

bool Build(void* parent, void* tree, float textPx, PickFn onPick) {
    Forget();
    g_onPick = onPick;
    void* const stack = NS::Spawn(L"Overlay", tree);
    void* const back = stack ? NS::Spawn(L"Image", tree) : nullptr;
    void* const col = back ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    void* const cap = col ? NS::Spawn(L"SizeBox", tree) : nullptr;
    void* const scroll = cap ? NS::SpawnScrollBox(cap, nullptr) : nullptr;
    void* const rows = scroll ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    if (!rows) return false;
    U::SetImageTintRaw(back, NS::Panel());
    U::AddChild(stack, back);
    U::SetSlotAlign(NS::SlotOf(back), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kFill);
    U::AddChild(stack, col);
    NS::SetSlotPadding(NS::SlotOf(col), P::off::UOverlaySlot_Padding, kPadPx, kPadPx, kPadPx, kPadPx);
    U::SetSizeBoxMaxHeight(cap, kMaxHeightPx);
    U::SetContent(cap, scroll);
    U::AddChild(scroll, rows);
    U::AddChild(col, cap);

    const std::vector<std::string>& names = CE::Names();
    void* row = nullptr;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i % kColumns == 0) {
            row = NS::Spawn(L"HorizontalBox", tree);
            if (!row || !U::AddChild(rows, row)) return false;
            NS::SetSlotPadding(NS::SlotOf(row), P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, kGapPx);
            E::SetWidgetVisibility(row, kSelfHitTestInvisible);
        }
        if (!AddCell(row, tree, names[i])) return false;
    }
    g_name = NS::AddText(col, L"", static_cast<int32_t>(textPx + 0.5f), NS::Dim(), NS::kJustLeft, 0.f);
    if (!g_name) return false;
    E::SetWidgetVisibility(g_name, kHitTestInvisible);
    E::SetWidgetVisibility(back, kHitTestInvisible);
    for (void* w : {stack, col, cap, rows}) E::SetWidgetVisibility(w, kSelfHitTestInvisible);
    E::SetWidgetVisibility(scroll, kVisible);
    E::SetWidgetVisibility(stack, kCollapsed);   // before it joins the panels: a build that fails below leaves nothing on screen
    // The panel takes the width of its cells and stands at the bar's right.
    // The bar is on screen by now, so the slot is told by its own setter: a value written into it would not reach the layout.
    void* const slot = U::AddChild(parent, stack);
    const uint8_t right = NS::kRight;
    if (!slot || !U::CallOneValue(slot, L"VerticalBoxSlot", L"SetHorizontalAlignment", &right, sizeof(right))) return false;
    g_panel = stack;
    return true;
}

bool Built() { return g_panel != nullptr; }

void Show(bool shown) {
    if (!g_panel || shown == g_shown) return;
    g_shown = shown;
    E::SetWidgetVisibility(g_panel, shown ? kSelfHitTestInvisible : kCollapsed);
    if (!shown && g_name) E::SetWidgetText(g_name, L"");
}

bool Shown() { return g_shown; }

void Forget() {
    for (const Cell& c : g_cells) WC::Unbind(c.button);
    g_cells.clear();
    g_panel = nullptr;
    g_name = nullptr;
    g_onPick = nullptr;
    g_shown = false;
}

}  // namespace ui::chat_emoji_grid
