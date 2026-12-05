#include "ui/native_screen.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cmath>
#include <cstdlib>

namespace ui::native_screen {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace U = ue_wrap::umg;
namespace P = ue_wrap::profile;

void WriteChildSize(void* slot, size_t sizeOff, float weight) {
    auto* s = reinterpret_cast<uint8_t*>(slot) + sizeOff;
    *reinterpret_cast<float*>(s + P::off::FSlateChildSize_Value) = weight > 0.f ? weight : 1.f;
    *(s + P::off::FSlateChildSize_SizeRule) = weight > 0.f ? 1 : 0;
}

bool Probe(void* panel, int32_t i, long cx, long cy,
           const ue_wrap::FVector2D& panelTl, const ue_wrap::FVector2D& panelSz) {
    void* child = U::ChildAt(panel, i);
    ue_wrap::FVector2D tl{}, sz{};
    if (!child || !U::WidgetScreenRect(child, tl, sz) || sz.X < 1.f || sz.Y < 1.f)
        return false;
    if (static_cast<long>(std::floor(tl.Y)) > cy) return false;
    const float top = tl.Y > panelTl.Y ? tl.Y : panelTl.Y;
    const float bot = (tl.Y + sz.Y) < (panelTl.Y + panelSz.Y) ? (tl.Y + sz.Y)
                                                              : (panelTl.Y + panelSz.Y);
    if (bot <= top) return false;
    return cy >= static_cast<long>(std::floor(top)) &&
           cy <  static_cast<long>(std::floor(bot)) &&
           cx >= static_cast<long>(std::floor(tl.X)) &&
           cx <  static_cast<long>(std::floor(tl.X + sz.X));
}

int32_t g_activeIndex = -1;
uint64_t g_menuTickSeq = 0;
bool g_inMenuTick = false;

void* g_borderDonor = nullptr;
void* g_bgDonor     = nullptr;
void* g_scrollDonor = nullptr;
bool  g_borderDonorTried = false;

}  // namespace

FLinearColor Srgb(int r, int g, int b, float a) {
    auto f = [](int v) {
        const float c = static_cast<float>(v) / 255.f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return FLinearColor{f(r), f(g), f(b), a};
}

FLinearColor Panel()  { return Srgb(0x16, 0x16, 0x18); }
FLinearColor Border() { return Srgb(0x64, 0x64, 0x64); }
FLinearColor RowBg()  { return Srgb(0x24, 0x24, 0x26); }
FLinearColor RowSel() { return Srgb(0x4A, 0x22, 0x05); }
FLinearColor Text()   { return Srgb(0xFF, 0xFF, 0xFF); }
FLinearColor Accent() { return Srgb(0xFF, 0x7C, 0x00); }
FLinearColor Hover()  { return Srgb(0xFF, 0xBC, 0x00); }
FLinearColor Amber()  { return Srgb(0xFF, 0xAA, 0x00); }
FLinearColor Dim()    { return Srgb(0xA5, 0xA5, 0xA5); }
FLinearColor Own()    { return Srgb(0x9E, 0xEA, 0xB3); }
FLinearColor Bad()    { return Srgb(0xFF, 0x30, 0x30); }
FLinearColor Black()  { return Srgb(0x0C, 0x0C, 0x0E); }

void* ReadPtr(void* base, int32_t off) {
    return (base && off >= 0) ? *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(base) + off)
                              : nullptr;
}

void* SwitcherChild(void* switcher, const wchar_t* className) {
    const int32_t n = U::ChildCount(switcher);
    for (int32_t i = 0; i < n && i < 64; ++i) {
        void* c = U::ChildAt(switcher, i);
        if (c && R::ClassNameOf(c) == className) return c;
    }
    return nullptr;
}

void* DonorField(void* owner, const wchar_t* field) {
    if (!owner) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(owner), field);
    return ReadPtr(owner, off);
}

void* DonorChild(void* userWidget, const wchar_t* name) {
    if (!userWidget) return nullptr;
    void* tree = DonorField(userWidget, L"WidgetTree");
    if (!tree) return nullptr;
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* o = R::ObjectAt(i);
        if (!o || !R::IsLiveByIndex(o, i)) continue;
        if (R::OuterOf(o) != tree) continue;
        if (R::NameEquals(R::NameOf(o), name)) return o;
    }
    return nullptr;
}

void* Spawn(const wchar_t* cls, void* outer) {
    void* k = R::FindClass(cls);
    return k ? E::SpawnUObject(k, outer) : nullptr;
}

void* AddText(void* panel, const wchar_t* initial, int32_t size, const FLinearColor& col,
              uint8_t justify, float fillWeight) {
    void* t = Spawn(P::name::TextBlockClass, panel);
    if (!t) return nullptr;
    U::StyleTextBlock(t, size, col, justify);
    E::SetWidgetText(t, initial);
    void* slot = U::AddChild(panel, t);
    if (slot && fillWeight > 0.f) {
        auto* s = reinterpret_cast<uint8_t*>(slot) + P::off::UHorizontalBoxSlot_Size;
        *reinterpret_cast<float*>(s + P::off::FSlateChildSize_Value) = fillWeight;
        *(s + P::off::FSlateChildSize_SizeRule) = 1;
        U::SetSlotAlign(slot, P::off::UHorizontalBoxSlot_HAlign,
                        P::off::UHorizontalBoxSlot_VAlign, kFill, kCenter);
        U::SetClipping(t, 1);
        auto* pad = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(slot) +
                                             P::off::UHorizontalBoxSlot_Padding);
        pad[0] = 0.f; pad[1] = 0.f; pad[2] = 18.f; pad[3] = 0.f;
    }
    return t;
}

void SetHSlot(void* slot, float weight, uint8_t h, uint8_t v) {
    if (!slot) return;
    WriteChildSize(slot, P::off::UHorizontalBoxSlot_Size, weight);
    U::SetSlotAlign(slot, P::off::UHorizontalBoxSlot_HAlign,
                    P::off::UHorizontalBoxSlot_VAlign, h, v);
}

void SetVSlot(void* slot, float weight, uint8_t h, uint8_t v) {
    if (!slot) return;
    WriteChildSize(slot, P::off::UVerticalBoxSlot_Size, weight);
    U::SetSlotAlign(slot, P::off::UVerticalBoxSlot_HAlign,
                    P::off::UVerticalBoxSlot_VAlign, h, v);
}

void* SlotOf(void* widget) {
    return ReadPtr(widget, static_cast<int32_t>(P::off::UWidget_Slot));
}

void* AddHFill(void* hbox, void* child, float weight, uint8_t h, uint8_t v) {
    void* slot = U::AddChild(hbox, child);
    SetHSlot(slot, weight, h, v);
    return slot;
}

void* AddVFill(void* vbox, void* child, float weight, uint8_t h, uint8_t v) {
    void* slot = U::AddChild(vbox, child);
    SetVSlot(slot, weight, h, v);
    return slot;
}

void SetSlotPadding(void* slot, size_t padOff, float l, float t, float r, float b) {
    if (!slot) return;
    auto* pad = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(slot) + padOff);
    pad[0] = l; pad[1] = t; pad[2] = r; pad[3] = b;
}

void SetBorderDonor(void* donorImage) {
    if (donorImage) {
        void* art = ReadPtr(donorImage, static_cast<int32_t>(P::off::UImage_Brush +
                                                             P::off::FSlateBrush_ResourceObject));
        if (!art) {
            UE_LOGW("native_screen: frame donor %p has no brush art -- refused", donorImage);
            g_borderDonorTried = true;
            return;
        }
    }
    g_borderDonor = donorImage;
    g_borderDonorTried = true;
}

void SetBgDonor(void* donorImage) {
    if (!donorImage) return;
    void* art = ReadPtr(donorImage, static_cast<int32_t>(P::off::UImage_Brush +
                                                         P::off::FSlateBrush_ResourceObject));
    if (art) g_bgDonor = donorImage;
}

void SetScrollDonor(void* donorScrollBox) {
    if (donorScrollBox) g_scrollDonor = donorScrollBox;
}

void ForgetBorderDonor() {
    g_borderDonor = nullptr;
    g_bgDonor     = nullptr;
    g_scrollDonor = nullptr;
    g_borderDonorTried = false;
}

bool BorderDonorResolved() { return g_borderDonorTried; }

void ResolveDonorsFromSwitcher(void* switcher) {
    if (!switcher || g_borderDonorTried) return;
    void* settings = SwitcherChild(switcher, L"ui_settings_C");
    if (!settings) return;
    if (void* border = DonorChild(settings, L"image_border"))
        SetBorderDonor(border);
    else
        g_borderDonorTried = true;
    if (void* bg = DonorChild(settings, L"Image_30"))
        SetBgDonor(bg);
    if (void* sb = DonorField(settings, L"scrollboxRoot"))
        SetScrollDonor(sb);
}

void StyleScrollBox(void* scrollBox) {
    if (!scrollBox || !g_scrollDonor) return;
    U::CloneStyle(scrollBox, P::off::UScrollBox_WidgetBarStyle, g_scrollDonor,
                  P::off::UScrollBox_WidgetBarStyle, P::off::FScrollBarStyle_Size,
                  P::off::FScrollBarStyleBrushes, 9);
}

bool PointerLit(bool hovered, bool selected) { return hovered && !selected; }

void ApplySelectableSkin(void* face, void* edge, bool hovered, bool selected) {
    static const FLinearColor kFace    = RowBg();
    static const FLinearColor kFaceHov = Srgb(0x2F, 0x28, 0x22);
    static const FLinearColor kChosen  = RowSel();
    static const FLinearColor kEdge    = Border();
    static const FLinearColor kLit     = Hover();
    static const FLinearColor kSelEdge = Accent();
    if (face) U::SetImageTint(face, selected ? kChosen : (hovered ? kFaceHov : kFace));
    if (edge) U::SetImageTint(edge, selected ? kSelEdge : (hovered ? kLit : kEdge));
}

bool FramedBoxParts(void* overlay, FramedParts& out) {
    if (!overlay) return false;
    const int32_t n = U::ChildCount(overlay);
    if (n < 2) return false;
    void* c0 = U::ChildAt(overlay, 0);
    void* c1 = U::ChildAt(overlay, 1);
    if (!c0 || !c1) return false;
    if (!R::NameEquals(R::NameOf(R::ClassOf(c0)), P::name::ImageClass) ||
        !R::NameEquals(R::NameOf(R::ClassOf(c1)), P::name::ImageClass)) {
        return false;
    }
    out.content = n >= 3 ? U::ChildAt(overlay, 2) : nullptr;
    const auto resourceObject = [](void* img) -> void* {
        return img ? *reinterpret_cast<void**>(static_cast<uint8_t*>(img) +
                                               P::off::UImage_Brush +
                                               P::off::FSlateBrush_ResourceObject)
                   : nullptr;
    };
    if (resourceObject(c1)) {
        out.face = c0;
        out.edge = c1;
    } else {
        out.edge = c0;
        out.face = c1;
    }
    return true;
}

void* AddFramedBox(void* parent, const FLinearColor& fill, float borderPx, bool useWindowBg) {
    void* box = Spawn(L"Overlay", parent);
    if (!box) return nullptr;
    void* edge = Spawn(L"Image", box);
    void* face = Spawn(L"Image", box);
    if (!edge || !face) return nullptr;

    bool framed = false;
    if (g_borderDonor) {
        static constexpr size_t kOneBrush[1] = {0};
        framed = U::CloneStyle(edge, P::off::UImage_Brush, g_borderDonor, P::off::UImage_Brush,
                               P::off::FSlateBrush_Size, kOneBrush, 1);
    }
    if (!framed) U::SetImageTintRaw(edge, Border());

    bool bgCloned = false;
    if (useWindowBg && g_bgDonor) {
        static constexpr size_t kOneBrush[1] = {0};
        bgCloned = U::CloneStyle(face, P::off::UImage_Brush, g_bgDonor, P::off::UImage_Brush,
                                 P::off::FSlateBrush_Size, kOneBrush, 1);
    }
    if (bgCloned)
        U::SetImageTintRaw(face, FLinearColor{1.f, 1.f, 1.f, 1.f});
    else
        U::SetImageTintRaw(face, fill);

    E::SetWidgetVisibility(edge, 3);
    E::SetWidgetVisibility(face, 3);

    if (framed) {
        if (void* s = U::AddChild(box, face))
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
        if (void* s = U::AddChild(box, edge))
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
    } else {
        if (void* s = U::AddChild(box, edge))
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
        if (void* s = U::AddChild(box, face)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
            auto* pad = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(s) +
                                                 P::off::UOverlaySlot_Padding);
            pad[0] = pad[1] = pad[2] = pad[3] = borderPx;
        }
    }
    return box;
}

bool BuildWindowShell(void* switcher, float widthPx, float heightPx, const wchar_t* title,
                      WindowShell& out) {
    out = WindowShell{};
    if (!switcher) return false;
    ResolveDonorsFromSwitcher(switcher);

    constexpr float kBorderPx = 2.f;
    constexpr float kPadPx    = kNativeRingPx;

    void* root = Spawn(P::name::UserWidgetClass, switcher);
    void* tree = root ? Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* ovl  = tree ? Spawn(L"Overlay", tree) : nullptr;
    if (!root || !tree || !ovl) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = ovl;

    void* scrim = Spawn(L"Image", ovl);
    if (!scrim) return false;
    U::SetImageTintRaw(scrim, FLinearColor{0.f, 0.f, 0.f, 0.55f});
    E::SetWidgetVisibility(scrim, 0);
    if (void* s = U::AddChild(ovl, scrim))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);

    void* winBox = Spawn(L"SizeBox", ovl);
    void* winOvl = winBox ? AddFramedBox(winBox, Panel(), kBorderPx, /*useWindowBg=*/true) : nullptr;
    void* col    = winOvl ? Spawn(L"VerticalBox", winOvl) : nullptr;
    if (!winBox || !winOvl || !col) return false;
    U::SetSizeBoxWidth(winBox, widthPx);
    U::SetSizeBoxHeight(winBox, heightPx);
    if (void* s = U::AddChild(winOvl, col)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
        SetSlotPadding(s, P::off::UOverlaySlot_Padding, kPadPx + 4.f, kPadPx + 4.f, kPadPx + 4.f, kPadPx + 4.f);
    }
    U::SetContent(winBox, winOvl);
    if (void* s = U::AddChild(ovl, winBox))
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kCenter, kCenter);

    void* titleRowPtr = nullptr;
    if (title) {
        if (void* titleBox = AddFramedBox(col, Black(), kBorderPx)) {
            if (void* titleRow = Spawn(L"HorizontalBox", titleBox)) {
                titleRowPtr = titleRow;
                AddText(titleRow, title, 22, Accent(), kJustCenter, 1.f);
                if (void* s = U::AddChild(titleBox, titleRow)) {
                    U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kCenter);
                    SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 6.f, 8.f, 6.f);
                }
            }
            if (void* s = U::AddChild(col, titleBox))
                SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 8.f);
        }
    }

    out.box      = winBox;
    out.root     = root;
    out.scrim    = scrim;
    out.column   = col;
    out.overlay  = winOvl;
    out.titleRow = titleRowPtr;
    return true;
}

void* BuildButton(void* parent, void* donorBtn, const wchar_t* label, int32_t fontSize) {
    void* b = Spawn(P::name::ButtonClass, parent);
    if (!b) return nullptr;
    U::CloneButtonStyle(b, donorBtn);
    if (void* t = Spawn(P::name::TextBlockClass, b)) {
        U::StyleTextBlock(t, fontSize, Accent(), kJustCenter);
        E::SetWidgetText(t, label);
        U::SetContent(b, t);
        if (void* cslot = ReadPtr(t, static_cast<int32_t>(P::off::UWidget_Slot))) {
            auto* cs = reinterpret_cast<uint8_t*>(cslot);
            *(cs + P::off::UButtonSlot_HAlign) = kCenter;
            *(cs + P::off::UButtonSlot_VAlign) = kCenter;
            auto* pad = reinterpret_cast<float*>(cs + P::off::UButtonSlot_Padding);
            pad[0] = 16.f; pad[1] = 6.f; pad[2] = 16.f; pad[3] = 6.f;
        }
    }
    if (void* s = U::AddChild(parent, b))
        U::SetSlotAlign(s, P::off::UHorizontalBoxSlot_HAlign,
                        P::off::UHorizontalBoxSlot_VAlign, kCenter, kCenter);
    return b;
}

void BeginMenuTick(void* switcher) {
    ++g_menuTickSeq;
    g_inMenuTick = true;
    g_activeIndex = switcher ? ue_wrap::umg::SwitcherIndex(switcher) : -1;
}

void EndMenuTick() {
    g_inMenuTick = false;
    g_activeIndex = -1;
}

int32_t ActiveIndex() { return g_activeIndex; }

int32_t SafePriorIndex(int32_t live, int32_t ourIndex, int32_t previous) {
    if (live < 0 || live == ourIndex) return previous;
    return live;
}

int32_t ChildAtCursor(void* panel, int32_t count, long cx, long cy, int32_t hint) {
    if (!panel || count <= 0) return -1;
    ue_wrap::FVector2D tl{}, sz{};
    if (!U::WidgetScreenRect(panel, tl, sz) || sz.X < 1.f || sz.Y < 1.f) return -1;
    if (cx < static_cast<long>(std::floor(tl.X)) ||
        cx >= static_cast<long>(std::floor(tl.X + sz.X)) ||
        cy < static_cast<long>(std::floor(tl.Y)) ||
        cy >= static_cast<long>(std::floor(tl.Y + sz.Y)))
        return -1;
    if (hint >= 0 && hint < count && Probe(panel, hint, cx, cy, tl, sz))
        return hint;
    for (int32_t i = 0; i < count; ++i) {
        if (i == hint) continue;
        if (Probe(panel, i, cx, cy, tl, sz)) return i;
    }
    return -1;
}

bool CursorInWidgetSpace(long& outX, long& outY) {
    POINT c{};
    if (!::GetCursorPos(&c)) return false;
    static uint64_t sSeq = 0;
    static POINT sAt{};
    static bool sOk = false;
    static long sX = 0, sY = 0;
    if (g_inMenuTick && sSeq == g_menuTickSeq && sAt.x == c.x && sAt.y == c.y) {
        if (sOk) { outX = sX; outY = sY; }
        return sOk;
    }
    sSeq = g_inMenuTick ? g_menuTickSeq : 0;
    sAt = c;
    sOk = false;
    POINT cli = c;
    if (HWND hwnd = ::GetActiveWindow()) ::ScreenToClient(hwnd, &cli);
    ue_wrap::FVector2D abs{};
    if (!U::CursorToWidgetAbsolute(
            ue_wrap::FVector2D{static_cast<float>(cli.x), static_cast<float>(cli.y)}, abs)) {
        return false;
    }
    outX = sX = static_cast<long>(abs.X);
    outY = sY = static_cast<long>(abs.Y);
    sOk = true;
    return true;
}

bool WidgetContains(void* w, long hx, long hy) {
    if (!w) return false;
    ue_wrap::FVector2D tl{}, sz{};
    if (!U::WidgetScreenRect(w, tl, sz) || sz.X < 1.f || sz.Y < 1.f) return false;
    return hx >= static_cast<long>(std::floor(tl.X)) &&
           hx <  static_cast<long>(std::floor(tl.X + sz.X)) &&
           hy >= static_cast<long>(std::floor(tl.Y)) &&
           hy <  static_cast<long>(std::floor(tl.Y + sz.Y));
}

bool CursorOverWidget(void* w) {
    if (!w) return false;
    long hx = 0, hy = 0;
    if (!CursorInWidgetSpace(hx, hy)) return false;
    return WidgetContains(w, hx, hy);
}

void FitProbe::Tick(void* frame, void* footer, const char* layout) {
    if (!dirty_ || !frame || !footer) return;
    ue_wrap::FVector2D ftl{}, fsz{}, btl{}, bsz{};
    if (!U::WidgetScreenRect(frame, ftl, fsz) || fsz.Y < 1.f) return;
    if (!U::WidgetScreenRect(footer, btl, bsz) || bsz.Y < 1.f) return;
    dirty_ = false;
    const float scale = windowH_ > 0.f ? fsz.Y / windowH_ : 1.f;
    const float over = ((btl.Y + bsz.Y) - (ftl.Y + fsz.Y)) / (scale > 0.f ? scale : 1.f);
    if (last_ != kNever && std::fabs(over - last_) < 1.f && layout == lastLayout_) return;
    last_ = over;
    lastLayout_ = layout;
    if (over > 0.f)
        UE_LOGE("%s: [fit] FOOTER OUTSIDE THE FRAME by %.0f units (%s)", screen_, over, layout);
}

void HoverTracker::Reset() {
    lastX_ = lastY_ = -1;
    lastFrac_  = -2.f;
    lastCount_ = -1;
    index_     = -1;
    pending_   = false;
}

bool HoverTracker::Poll(void* panel, int32_t shownCount) {
    POINT c{};
    if (!::GetCursorPos(&c)) return false;
    const bool moved = (c.x != lastX_ || c.y != lastY_);
    lastX_ = c.x; lastY_ = c.y;

    float frac = lastFrac_;
    U::ViewOffsetFraction(panel, frac);
    const bool scrolled = (frac != lastFrac_) || (shownCount != lastCount_);
    lastFrac_  = frac;
    lastCount_ = shownCount;

    if (!moved && !scrolled && !pending_) return false;
    pending_ = moved || scrolled;

    long hx = 0, hy = 0;
    if (!CursorInWidgetSpace(hx, hy)) { index_ = -1; return true; }
    index_ = ChildAtCursor(panel, shownCount, hx, hy, index_);
    return true;
}

}  // namespace ui::native_screen