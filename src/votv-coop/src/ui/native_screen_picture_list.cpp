// ui/native_screen_picture_list.cpp -- see ui/native_screen_picture_list.h.

#include "ui/native_screen_picture_list.h"

#include "ui/native_screen.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>

namespace ui::native_screen {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace R  = ue_wrap::reflection;
namespace WC = ue_wrap::widget_click;

using ue_wrap::FLinearColor;

constexpr float kRowH = PictureList::kPicturePx + 8.f;   // a row: the picture and a margin of 4 above and below
constexpr float kLineH = 30.f;         // a heading or a disabled row: a line of text
constexpr float kGapPx = 3.f;          // between rows (kListGapPx)
constexpr float kBorderPx = 2.f;
constexpr float kPadPx = kNativeRingPx + 2.f;   // the list's inset inside the frame, clear of its inner band
constexpr int kZOrder = 1000;          // above the menu and every screen of ours

PictureList* g_open = nullptr;
std::atomic<bool> g_worldChanged{false};

// Game thread, inside the world identity's refresh: only the flag is stored.
void OnWorldChange() noexcept { g_worldChanged.store(true, std::memory_order_release); }

float RowHeight(const PictureList::Row& row) { return row.kind == PictureList::Row::Kind::Normal ? kRowH : kLineH; }

// A row that cannot be picked: a line of text, a heading in the section header's colour, a disabled one greyed.
void* AddLine(void* list, const PictureList::Row& row) {
    const bool heading = row.kind == PictureList::Row::Kind::Heading;
    void* const box = Spawn(L"SizeBox", list);
    void* const ovl = box ? Spawn(L"Overlay", box) : nullptr;
    // No fill weight: that writes a horizontal box's slot, and this text's slot is an overlay's.
    void* const text = ovl ? AddText(ovl, row.label.c_str(), heading ? 15 : 17, heading ? Accent() : Dim(), kJustLeft, 0.f)
                           : nullptr;
    if (!text) return nullptr;
    U::SetSizeBoxHeight(box, kLineH);
    E::SetWidgetVisibility(box, 0);
    U::SetSlotAlign(SlotOf(text), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kLeft, kCenter);
    SetSlotPadding(SlotOf(text), P::off::UOverlaySlot_Padding, heading ? 6.f : 10.f, 0.f, 6.f, 0.f);
    return U::SetContent(box, ovl) ? box : nullptr;
}

}  // namespace

int PictureList::PartOf(void* widget) const {
    if (!widget) return -1;
    for (size_t i = 0; i < parts_.size(); ++i)
        if (parts_[i].btn == widget) return static_cast<int>(i);
    return -1;
}

void PictureList::OnClicked(void* widget, void*) {
    if (!g_open) return;
    const int row = g_open->PartOf(widget);
    if (row >= 0) g_open->pendingPick_ = row;
}

void PictureList::OnHovered(void* widget, void*) {
    if (!g_open) return;
    const int row = g_open->PartOf(widget);
    if (row < 0) return;
    const int before = g_open->hovered_;
    g_open->hovered_ = row;
    if (before >= 0) g_open->Paint(before);
    g_open->Paint(row);
}

void PictureList::OnUnhovered(void* widget, void*) {
    if (!g_open) return;
    const int row = g_open->PartOf(widget);
    if (row < 0 || g_open->hovered_ != row) return;
    g_open->hovered_ = -1;
    g_open->Paint(row);
}

void PictureList::OnCatcher(void*, void*) {
    if (g_open) g_open->closeAsked_ = true;
}

void PictureList::Paint(int row) {
    if (row < 0 || row >= static_cast<int>(parts_.size())) return;
    const Part& p = parts_[static_cast<size_t>(row)];
    if (!p.btn) return;   // a heading or a disabled row keeps its colour
    const bool hovered = hovered_ == row, selected = selected_ == row;
    ApplySelectableSkin(p.face, p.edge, hovered, selected);
    E::SetTextBlockColorDispatch(p.label, selected ? Amber() : PointerLit(hovered, selected) ? Hover() : Text());
}

bool PictureList::Build(const std::vector<Row>& rows, float widthSlate, float xSlate, float ySlate, float heightSlate) {
    void* const outer = E::GetWorldContext();
    void* const root = outer ? Spawn(P::name::UserWidgetClass, outer) : nullptr;
    void* const tree = root ? Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const ovl = tree ? Spawn(L"Overlay", tree) : nullptr;
    if (!root || !tree || !ovl) return false;
    // The two back-pointers UMG writes for a cooked widget; without them the tree renders nothing.
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = ovl;

    // The catcher: a bare button over the whole screen around a clear image, which takes every click the list does not.
    void* const catcher = Spawn(L"Button", ovl);
    void* const clear = Spawn(L"Image", ovl);
    if (!catcher || !clear) return false;
    U::SetImageTintRaw(clear, FLinearColor{0.f, 0.f, 0.f, 0.f});
    E::SetWidgetVisibility(clear, 0);
    if (!U::WrapFlat(catcher, clear)) return false;
    void* const catcherSlot = U::AddChild(ovl, catcher);
    if (!catcherSlot) return false;
    U::SetSlotAlign(catcherSlot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);

    // The list: a framed box of fixed size, its rows in a scroll box when there are more than fit.
    const bool scrolls = static_cast<int>(rows.size()) > kMaxVisibleRows;
    void* const box = Spawn(L"SizeBox", ovl);
    void* const frame = box ? AddFramedBox(box, Panel(), kBorderPx) : nullptr;
    void* const list = frame ? Spawn(scrolls ? L"ScrollBox" : L"VerticalBox", frame) : nullptr;
    if (!box || !frame || !list) return false;
    U::SetSizeBoxWidth(box, widthSlate);
    U::SetSizeBoxHeight(box, heightSlate);
    if (void* s = U::AddChild(frame, list)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
        SetSlotPadding(s, P::off::UOverlaySlot_Padding, kPadPx, kPadPx, kPadPx, kPadPx);
    }
    U::SetContent(box, frame);

    std::vector<Part> parts;
    parts.reserve(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        Part p;
        if (rows[i].kind != Row::Kind::Normal) {
            void* const line = AddLine(list, rows[i]);
            if (!line) return false;
            if (void* s = U::AddChild(list, line)) U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, i + 1 < rows.size() ? kGapPx : 0.f);
            parts.push_back(p);
            continue;
        }
        void* const rowBox = Spawn(L"SizeBox", list);
        void* const btn = rowBox ? Spawn(L"Button", rowBox) : nullptr;
        void* const ovl2 = btn ? AddFramedBox(btn, RowBg(), kBorderPx) : nullptr;
        void* const hb = ovl2 ? Spawn(L"HorizontalBox", ovl2) : nullptr;
        void* const picBox = hb ? Spawn(L"SizeBox", hb) : nullptr;
        void* const image = picBox ? Spawn(L"Image", picBox) : nullptr;
        if (!image) return false;
        U::SetSizeBoxHeight(rowBox, kRowH);
        E::SetWidgetVisibility(rowBox, 0);
        U::SetSizeBoxWidth(picBox, kPicturePx);
        U::SetSizeBoxHeight(picBox, kPicturePx);
        U::SetContent(picBox, image);
        if (rows[i].texture) U::SetImageTexture(image, rows[i].texture);
        else U::SetImageTintRaw(image, Black());
        if (void* s = AddHFill(hb, picBox, 0.f, kLeft, kCenter))
            SetSlotPadding(s, P::off::UHorizontalBoxSlot_Padding, 4.f, 0.f, 0.f, 0.f);
        p.label = AddText(hb, rows[i].label.c_str(), 17, Text(), kJustLeft, 1.f);
        if (!p.label) return false;
        SetSlotPadding(SlotOf(p.label), P::off::UHorizontalBoxSlot_Padding, 10.f, 0.f, 10.f, 0.f);
        if (void* s = U::AddChild(ovl2, hb)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kCenter);
            SetSlotPadding(s, P::off::UOverlaySlot_Padding, 4.f, 0.f, 4.f, 0.f);
        }
        FramedParts fp{};
        if (!U::WrapFlat(btn, ovl2) || !U::SetContent(rowBox, btn) || !FramedBoxParts(ovl2, fp)) return false;
        if (void* s = U::AddChild(list, rowBox)) U::SetSlotPaddingLive(s, 0.f, 0.f, 0.f, i + 1 < rows.size() ? kGapPx : 0.f);
        p.btn = btn;
        p.edge = fp.edge;
        p.face = fp.face;
        p.image = image;
        parts.push_back(p);
    }

    void* const boxSlot = U::AddChild(ovl, box);
    if (!boxSlot) return false;
    U::SetSlotAlign(boxSlot, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kLeft, kTop);
    SetSlotPadding(boxSlot, P::off::UOverlaySlot_Padding, xSlate, ySlate, 0.f, 0.f);

    // Rooted before it reaches the viewport: a widget the collector may take is no popup to keep.
    if (!root_.Pin(root)) return false;
    if (!E::AddWidgetToViewport(root, kZOrder)) {
        root_.Release();
        return false;
    }
    rootIdx_ = R::SlotOf(root);
    catcher_ = catcher;
    scroll_ = scrolls ? list : nullptr;
    parts_ = std::move(parts);
    return true;
}

bool PictureList::Open(void* anchor, const std::vector<Row>& rows, int selected, PickFn onPick, void* user) {
    void* const world = E::GetWorldContext();
    ue_wrap::FVector2D topLeft{}, size{};
    if (!anchor || !world || !U::PixelRect(anchor, world, topLeft, size)) {
        UE_LOGW("native_screen: a picture list could not be placed (its anchor has no rect yet)");
        return false;
    }
    return OpenAt(topLeft, size, rows, selected, onPick, user);
}

bool PictureList::OpenAt(const ue_wrap::FVector2D& topLeft, const ue_wrap::FVector2D& size, const std::vector<Row>& rows,
                         int selected, PickFn onPick, void* user) {
    static const bool listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    (void)listening;
    if (g_open && g_open != this) g_open->Close();
    Close();
    if (rows.empty()) return false;

    void* const world = E::GetWorldContext();
    ue_wrap::FVector2D viewport{};
    float scale = 0.f;
    if (!world || !U::ViewportScale(world, scale) || scale <= 0.f || !E::GetViewportSize(viewport) || size.X <= 0.f) {
        UE_LOGW("native_screen: a picture list could not be placed (the viewport or the rect is unknown)");
        return false;
    }
    const int visible = std::min(static_cast<int>(rows.size()), kMaxVisibleRows);
    float height = (visible - 1) * kGapPx + 2.f * kPadPx;
    for (int i = 0; i < visible; ++i) height += RowHeight(rows[static_cast<size_t>(i)]);
    const float width = std::max(size.X / scale, kMinWidthPx);
    const float x = topLeft.X / scale;
    const float below = (topLeft.Y + size.Y) / scale;
    const float y = below + height <= viewport.Y / scale ? below : std::max(0.f, topLeft.Y / scale - height);

    g_worldChanged.store(false, std::memory_order_release);
    if (!Build(rows, width, x, y, height)) {
        UE_LOGW("native_screen: a picture list did not build");
        return false;
    }
    open_ = true;
    g_open = this;
    selected_ = selected;
    hovered_ = -1;
    pendingPick_ = -1;
    closeAsked_ = false;
    onPick_ = onPick;
    user_ = user;
    escape_.Reset();
    bool bound = WC::BindClicked(catcher_, &OnCatcher);
    for (const Part& p : parts_)
        if (p.btn)
            bound = bound && WC::BindClicked(p.btn, &OnClicked) && WC::BindDelegate(p.btn, L"OnHovered", &OnHovered) &&
                    WC::BindDelegate(p.btn, L"OnUnhovered", &OnUnhovered);
    if (!bound) {
        UE_LOGW("native_screen: a picture list's events could not be bound");
        Close();
        return false;
    }
    Paint(selected_);
    // The chosen row is in view when the list opens: the scroll box takes the request now and applies it when it is laid out.
    if (scroll_ && selected_ >= 0 && selected_ < static_cast<int>(parts_.size()))
        U::ScrollWidgetIntoView(scroll_, parts_[static_cast<size_t>(selected_)].btn);
    return true;
}

void PictureList::SetTexture(int row, void* texture) {
    if (!open_ || row < 0 || row >= static_cast<int>(parts_.size())) return;
    void* const image = parts_[static_cast<size_t>(row)].image;
    if (!image) return;
    if (texture) {
        U::SetImageTint(image, FLinearColor{1.f, 1.f, 1.f, 1.f});
        U::SetImageTexture(image, texture);
    } else {
        U::SetImageTint(image, Black());
    }
}

void PictureList::Close() {
    if (!open_) return;
    if (catcher_) WC::Unbind(catcher_);
    for (const Part& p : parts_)
        if (p.btn) WC::Unbind(p.btn);
    if (root_.Held() && R::IsLiveAt(root_.Raw(), rootIdx_)) E::RemoveWidgetFromViewport(root_.Raw());
    root_.Release();
    rootIdx_ = {};
    catcher_ = nullptr;
    scroll_ = nullptr;
    parts_.clear();
    open_ = false;
    selected_ = hovered_ = pendingPick_ = -1;
    closeAsked_ = false;
    if (g_open == this) g_open = nullptr;
}

void PictureList::Tick() {
    if (!open_) return;
    if (g_worldChanged.exchange(false, std::memory_order_acq_rel) || !R::IsLiveAt(root_.Raw(), rootIdx_)) {
        Close();
        return;
    }
    if (pendingPick_ >= 0) {
        const PickFn fn = onPick_;
        void* const user = user_;
        const int row = pendingPick_;
        Close();
        if (fn) fn(row, user);
        return;
    }
    uint32_t pressId = 0;
    if (closeAsked_ || escape_.Take(pressId)) Close();
}

void PictureList::Reveal(int row) {
    void* const btn = RowButton(row);
    if (scroll_ && btn) U::ScrollWidgetIntoView(scroll_, btn);
}

void* PictureList::RowButton(int row) const {
    return open_ && row >= 0 && row < static_cast<int>(parts_.size()) ? parts_[static_cast<size_t>(row)].btn : nullptr;
}

}  // namespace ui::native_screen
