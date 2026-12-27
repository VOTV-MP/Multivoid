// ui/native_window_frame.cpp -- see ui/native_window_frame.h. The look is measured from the game's own widget tree (the save
// screen's canvas_saveMessage in ui_saveSlots_C).

#include "ui/native_window_frame.h"

#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <cstdint>

namespace ui::native_window_frame {
namespace {

namespace NS = ui::native_screen;
namespace NR = ui::native_screen_rows;
namespace SB = ue_wrap::slate_brush;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;

constexpr float kTitleBandPx = 60.f;   // Attention: the title band's height, and the least ours takes
constexpr float kTitleMarginPx = 10.f; // the title's margin at its sides
constexpr float kStatusSidePx = 10.f;  // the status line's padding left and right
constexpr float kButtonW = 200.f;      // Attention: the button is 200 x 100 ...
constexpr float kButtonH = 100.f;
constexpr float kOverhangPx = 50.f;    // ... its top 50 above the window's bottom edge, so it hangs 50 below
constexpr float kLabelTopPx = 25.f;    // a button label's top padding
constexpr float kButtonLabelSidePx = 16.f;  // a button label's padding left and right
constexpr uint8_t kHitTestInvisible = 3;      // ESlateVisibility: this widget and its children take no pointer
constexpr uint8_t kSelfHitTestInvisible = 4;  // ... this widget takes none, its children still do
constexpr int32_t kTitlePx = 32;
constexpr int32_t kButtonLabelPx = 24;     // the engine's default text size: Attention's button label sets none
constexpr float kBandGapPx = 8.f;          // between what stands above and the bottom band
constexpr float kBandEdgePx = 4.f;         // the band's inset from the window's bottom edge (left and right come from the column)
constexpr float kBandPadPx = 9.f;          // above the band's first line and below its last: 50 around the 32 px picture
constexpr float kCheckLeftPx = 7.f;        // a check line's left edge past the body's inset (the game's checkbox sits at x 11)
// What a check line gives up of the window's width, so its label's width is the room that is left: the column's two insets, the
// line's left edge, the picture, the gap before the label, the gap before the (?), the (?) and the right margin (99).
constexpr float kChecksReservePx = 2.f * kFrameInsetPx + kCheckLeftPx + NR::kCheckPx + kCheckGapPx + kMarkGapPx + kMarkWidthPx +
                                   kBodyMarginPx;
constexpr int32_t kLabelPx = 16;

// Attention's own colours, linear as authored: the button label and the check label.
const ue_wrap::FLinearColor kButtonLabelTone{1.f, 0.2f, 0.f, 1.f};
const ue_wrap::FLinearColor kCheckLabelTone{1.f, 0.5f, 0.f, 1.f};

std::wstring W(const std::string& s) { return coop::text::FromUtf8Lossy(s.c_str()); }

void* Spawn(const wchar_t* cls, void* outer) { return NS::Spawn(cls, outer); }

// One pane of the two-pane body into `parent`: an overlay with the inner frame, and inside the frame's ring a VerticalBox
// for the owner's content. The window's own fill shows through. `pane` is the overlay the caller places; the content box
// is returned, null when a widget did not spawn.
void* BuildPane(void* parent, const Frame& frame, void*& pane) {
    pane = Spawn(L"Overlay", parent);
    void* box = pane ? Spawn(L"VerticalBox", pane) : nullptr;
    if (!box) return nullptr;
    Passive(pane);
    if (frame.haveArt) FillImage(pane, frame.art.border, NS::Border());
    U::AddChild(pane, box);
    Passive(box);
    CenterSlot(box, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(box), P::off::UOverlaySlot_Padding, kFrameInsetPx, kFrameInsetPx, kFrameInsetPx,
                       kFrameInsetPx);
    return box;
}

// The head, the two panes and the status line into `col`, under the title band.
bool BuildTwoPaneBody(void* col, float listWidth, Frame& out) {
    void* head = Spawn(L"VerticalBox", col);
    void* body = head ? Spawn(L"HorizontalBox", col) : nullptr;
    void* listBox = body ? Spawn(L"SizeBox", body) : nullptr;
    if (!listBox) return false;
    void* slot = NS::AddVFill(col, head, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kFrameInsetPx, 0.f, kFrameInsetPx, 0.f);
    Passive(head);
    slot = NS::AddVFill(col, body, 1.f, NS::kFill, NS::kFill);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kFrameInsetPx, 0.f, kFrameInsetPx, 0.f);
    Passive(body);

    void* listOverlay = nullptr;
    void* list = BuildPane(listBox, out, listOverlay);
    if (!list) return false;
    U::SetSizeBoxWidth(listBox, listWidth);
    U::SetContent(listBox, listOverlay);
    slot = NS::AddHFill(body, listBox, 0.f, NS::kFill, NS::kFill);
    NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, kPaneGapPx, 0.f);
    Passive(listBox);

    void* detailOverlay = nullptr;
    void* detail = BuildPane(body, out, detailOverlay);
    if (!detail) return false;
    NS::AddHFill(body, detailOverlay, 1.f, NS::kFill, NS::kFill);

    void* statusBox = Spawn(L"SizeBox", col);
    void* status = statusBox ? Spawn(P::name::TextBlockClass, statusBox) : nullptr;
    if (!status) return false;
    U::SetSizeBoxHeight(statusBox, kStatusPx);
    U::StyleTextBlock(status, kBodyPx, NS::Text(), NS::kJustLeft);
    Face(status);
    Inert(status);
    U::SetContent(statusBox, status);
    slot = NS::AddVFill(col, statusBox, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kStatusSidePx, kFrameInsetPx, kStatusSidePx, kEndPx);
    Passive(statusBox);

    out.head = head;
    out.listPane = list;
    out.detailPane = detail;
    out.listBox = listBox;
    out.status = status;
    return true;
}

}  // namespace

void* Passive(void* container) {
    if (container) E::SetWidgetVisibility(container, kSelfHitTestInvisible);
    return container;
}

void* Inert(void* leaf) {
    if (leaf) E::SetWidgetVisibility(leaf, kHitTestInvisible);
    return leaf;
}

void CenterSlot(void* widget, uint8_t h, uint8_t v) {
    U::SetSlotAlign(NS::SlotOf(widget), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, h, v);
}

void* FillImage(void* overlay, void* material, const ue_wrap::FLinearColor& flat) {
    void* img = Spawn(L"Image", overlay);
    if (!img) return nullptr;
    Inert(img);
    if (material) SB::SetImageBox(img, material);
    else U::SetImageTintRaw(img, flat);
    U::AddChild(overlay, img);
    CenterSlot(img, NS::kFill, NS::kFill);
    return img;
}

void Face(void* textBlock) { U::SetTextTypeface(textBlock, P::name::MenuFontTypeface); }

void* AddHelpMark(void* hbox, const std::string& help) {
    void* mark = NS::AddText(hbox, L"(?)", kBodyPx, NS::Dim(), NS::kJustCenter, 0.f);
    if (!mark) return nullptr;
    Face(mark);
    NS::SetHSlot(NS::SlotOf(mark), 0.f, NS::kCenter, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(mark), P::off::UHorizontalBoxSlot_Padding, kMarkGapPx, 0.f, 0.f, 0.f);
    E::SetWidgetVisibility(mark, 0);       // Visible: the hover must reach it
    // Each tooltip mints an FText that is kept on purpose (ftext_utils.cpp:106-108), bounded by the window's lines.
    if (!E::SetWidgetToolTip(mark, W(help).c_str()))
        UE_LOGW("native_window_frame: a tooltip did not set -- its (?) shows nothing on hover");
    return mark;
}

void* AddTextLine(void* column, const std::string& utf8, const ue_wrap::FLinearColor& colour, float sidePx, float above) {
    void* const text = NS::AddText(column, W(utf8).c_str(), kBodyPx, colour, NS::kJustLeft, 0.f);
    if (!text) return nullptr;
    Face(text);
    Inert(text);
    U::SetAutoWrapText(text, true);
    NS::SetSlotPadding(NS::SlotOf(text), P::off::UVerticalBoxSlot_Padding, sidePx, above, sidePx, 0.f);
    return text;
}

float WrapWidth(int windowWidth) { return static_cast<float>(windowWidth) - kChecksReservePx; }

void* AddWrappedText(void* hbox, const std::string& text, int32_t px, const ue_wrap::FLinearColor& tone, uint8_t justify,
                     float maxW, float leftGap) {
    void* box = Spawn(L"SizeBox", hbox);
    void* t = box ? Spawn(P::name::TextBlockClass, box) : nullptr;
    if (!box || !t) return nullptr;
    U::StyleTextBlock(t, px, tone, justify);
    Face(t);
    E::SetWidgetText(t, W(text).c_str());
    // Automatic wrapping would wrap at the width this very text got before, and a narrow first layout then stays.
    U::SetTextWrapAt(t, maxW);
    U::SetSizeBoxMaxWidth(box, maxW);
    U::SetContent(box, t);
    void* slot = NS::AddHFill(hbox, box, 0.f, NS::kLeft, NS::kCenter);
    NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, leftGap, 0.f, 0.f, 0.f);
    Inert(box);
    return box;
}

bool AddCheckLine(void* column, const std::string& label, const std::string& help, bool on, float labelMaxW, float above,
                  float below, CheckLine& out) {
    out = CheckLine{};
    void* hb = Spawn(L"HorizontalBox", column);
    if (!hb) return false;
    void* vslot = NS::AddVFill(column, hb, 0.f, NS::kLeft, NS::kTop);
    NS::SetSlotPadding(vslot, P::off::UVerticalBoxSlot_Padding, kCheckLeftPx, above, kBodyMarginPx, below);
    Passive(hb);
    NR::Row row;
    row.controls = hb;
    out.button = NR::BuildCheckButton(row, &out.image);
    if (!out.button) return false;
    NR::SetCheck(out.image, on);
    void* const box = AddWrappedText(hb, label, kLabelPx, kCheckLabelTone, NS::kJustLeft, labelMaxW, kCheckGapPx);
    if (!box) return false;
    out.label = U::ChildAt(box, 0);
    return help.empty() || AddHelpMark(hb, help) != nullptr;
}

bool SetCheckEnabled(const CheckLine& line, bool enabled) {
    if (!line.button || !U::SetWidgetEnabled(line.button, enabled)) return false;
    return line.label && E::SetTextBlockColorDispatch(line.label, enabled ? kCheckLabelTone : NS::Dim());
}

void* AddBottomBand(const Frame& frame) {
    void* const col = frame.column;
    void* bar = Spawn(L"Overlay", col);
    if (!bar) return nullptr;
    NS::SetSlotPadding(NS::AddVFill(col, bar, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, 0.f, kBandGapPx,
                       0.f, kBandEdgePx);
    Passive(bar);
    if (frame.haveArt) FillImage(bar, frame.art.border, NS::Border());   // the frame is Inert; the lines take the pointer
    void* lines = Spawn(L"VerticalBox", bar);
    if (!lines) return nullptr;
    U::AddChild(bar, lines);
    Passive(lines);
    CenterSlot(lines, NS::kFill, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(lines), P::off::UOverlaySlot_Padding, 0.f, kBandPadPx, 0.f, kBandPadPx);
    return lines;
}

void* AddButton(const Frame& frame, const std::string& label, float gapAfter) {
    void* row = frame.buttonRow;
    void* box = Spawn(L"SizeBox", row);
    void* btn = box ? Spawn(P::name::ButtonClass, box) : nullptr;
    void* text = btn ? Spawn(P::name::TextBlockClass, btn) : nullptr;
    if (!box || !btn || !text) return nullptr;
    U::SetSizeBoxMinWidth(box, kButtonW);
    U::SetSizeBoxHeight(box, kButtonH);
    if (frame.haveArt) {
        SB::ButtonLook look;
        look.face = frame.art.button;
        look.clickSound = frame.art.clickSound;
        look.rolloverSound = frame.art.rolloverSound;
        SB::SetButtonStyle(btn, look);
    }
    U::StyleTextBlock(text, kButtonLabelPx, kButtonLabelTone, NS::kJustCenter);
    Face(text);
    E::SetWidgetText(text, W(label).c_str());
    U::SetContent(btn, text);
    if (void* cslot = NS::SlotOf(text)) {
        auto* cs = reinterpret_cast<uint8_t*>(cslot);
        *(cs + P::off::UButtonSlot_HAlign) = NS::kCenter;
        *(cs + P::off::UButtonSlot_VAlign) = NS::kCenter;
        NS::SetSlotPadding(cslot, P::off::UButtonSlot_Padding, kButtonLabelSidePx, kLabelTopPx, kButtonLabelSidePx, 0.f);
    }
    U::SetContent(box, btn);
    // A focused button is pressed by Space or Enter: the window's keys are the surface's, and the click counts only by pointer.
    *(reinterpret_cast<uint8_t*>(btn) + P::off::UButton_IsFocusable) = 0;
    void* slot = NS::AddHFill(row, box, 0.f, NS::kFill, NS::kFill);
    NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, gapAfter, 0.f);
    Passive(box);
    return btn;
}

bool SetButtonEnabled(void* button, bool enabled) {
    if (!button || !U::SetWidgetEnabled(button, enabled)) return false;
    void* const text = U::ChildAt(button, 0);
    return text && E::SetTextBlockColorDispatch(text, enabled ? kButtonLabelTone : NS::Dim());
}

// The button's SizeBox is what the row lays out, so it is what leaves the row (ESlateVisibility: Collapsed 1, Hidden 2,
// SelfHitTestInvisible 4).
bool SetButtonShown(void* button, bool shown) {
    void* const box = U::WidgetParent(button);
    return box && E::SetWidgetVisibility(box, shown ? 4 : 1);
}

std::optional<bool> ButtonShown(void* button) {
    void* const box = U::WidgetParent(button);
    const std::optional<uint8_t> v = box ? U::WidgetVisibility(box) : std::nullopt;
    if (!v) return std::nullopt;
    return *v != 1 && *v != 2;
}

bool Build(const Spec& spec, Frame& out) {
    out = Frame{};
    out.haveArt = SB::LoadArt(out.art);
    if (!out.haveArt)
        UE_LOGW("native_window_frame: the game's brushes did not load (named above) -- '%s' is drawn flat", spec.tag);

    void* root = nullptr;
    void* ovl = nullptr;
    if (!NS::SpawnTreeRoot(E::GetWorldContext(), root, ovl)) return false;

    // The scrim: it dims what is behind and takes the clicks that miss the window.
    void* scrim = Spawn(L"Image", ovl);
    if (!scrim) return false;
    U::SetImageTintRaw(scrim, ue_wrap::FLinearColor{0.f, 0.f, 0.f, spec.scrimAlpha});
    E::SetWidgetVisibility(scrim, 0);
    U::AddChild(ovl, scrim);
    CenterSlot(scrim, NS::kFill, NS::kFill);

    // The stack: a fixed width, in the middle of the screen, an Overlay of two slots: the button row FIRST, then the window,
    // so the window paints over the row's upper half (the game's button sits under its window's parts the same way). The
    // window's fill image is Visible and takes the pointer over that half: the button's hidden half is never hit.
    // The window's slot keeps the overhang's room above and below, so the window sits where it would with nothing hanging.
    void* winBox = Spawn(L"SizeBox", ovl);
    void* stack = winBox ? Spawn(L"Overlay", winBox) : nullptr;
    void* row = stack ? Spawn(L"HorizontalBox", stack) : nullptr;
    void* win = stack ? Spawn(L"Overlay", stack) : nullptr;
    if (!winBox || !stack || !row || !win) return false;
    U::SetSizeBoxWidth(winBox, static_cast<float>(spec.width));
    // The box holds the window with the overhang's room above and below it, so a set height is the window's plus both.
    if (spec.height > 0) U::SetSizeBoxHeight(winBox, static_cast<float>(spec.height) + 2.f * kOverhangPx);
    U::SetContent(winBox, stack);
    U::AddChild(ovl, winBox);
    CenterSlot(winBox, NS::kCenter, NS::kCenter);
    // The buttons: centred and bottom-aligned, 100 high, so the row's top is 50 above the window's bottom edge and 50 of it
    // hangs below. The Back button sits left of the Confirm one.
    U::AddChild(stack, row);
    CenterSlot(row, NS::kCenter, NS::kBottom);
    Passive(row);
    U::AddChild(stack, win);
    CenterSlot(win, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(win), P::off::UOverlaySlot_Padding, 0.f, kOverhangPx, 0.f, kOverhangPx);
    Passive(winBox);
    Passive(stack);
    Passive(win);

    // The fill is Visible, so it takes the pointer inside the window (a drill's control press builds one Inert, to show that a
    // click on the window then reaches the button under it); with no material it is the flat tint, the same image.
    void* fill = FillImage(win, out.haveArt ? out.art.background : nullptr, NS::Panel());
    if (!fill) return false;
    if (spec.fillTakesPointer && !E::SetWidgetVisibility(fill, 0)) {
        UE_LOGE("native_window_frame: the window's fill of '%s' could not be made Visible -- its buttons' hidden halves would "
                "take the pointer, so the window is not shown", spec.tag);
        return false;
    }
    if (out.haveArt) FillImage(win, out.art.border, NS::Border());

    void* col = Spawn(L"VerticalBox", win);
    if (!col) return false;
    U::AddChild(win, col);
    Passive(col);
    CenterSlot(col, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(col), P::off::UOverlaySlot_Padding, kFrameInsetPx, 0.f, kFrameInsetPx, 0.f);

    // The title band: at least 60 high at the window's top, the title centred with its margin and wrapped at the band's width,
    // so the band grows by the title's further lines; an inner frame inset 4 from the left, top and right over it. The window's
    // own fill shows through; the band has none.
    void* band = Spawn(L"SizeBox", col);
    void* bandOvl = band ? Spawn(L"Overlay", band) : nullptr;
    if (!band || !bandOvl) return false;
    if (!U::SetSizeBoxMinHeight(band, kTitleBandPx))
        UE_LOGW("native_window_frame: a title band did not take its least height -- it is as high as its title");
    U::SetContent(band, bandOvl);
    Passive(bandOvl);
    out.titleBand = bandOvl;
    if (out.haveArt) {
        void* titleFrame = FillImage(bandOvl, out.art.border, NS::Border());
        if (titleFrame)
            NS::SetSlotPadding(NS::SlotOf(titleFrame), P::off::UOverlaySlot_Padding, 0.f, kFrameInsetPx, 0.f, 0.f);
    }
    if (void* title = NS::AddText(bandOvl, W(spec.title).c_str(), kTitlePx, NS::Text(), NS::kJustCenter, 0.f)) {
        out.title = title;
        Face(title);
        Inert(title);
        U::SetAutoWrapText(title, true);
        CenterSlot(title, NS::kFill, NS::kCenter);
        // Above and below only the frame's inset, so one line of the title fits the band's least height.
        NS::SetSlotPadding(NS::SlotOf(title), P::off::UOverlaySlot_Padding, kTitleMarginPx, kFrameInsetPx, kTitleMarginPx,
                           kFrameInsetPx);
    }
    NS::AddVFill(col, band, 0.f, NS::kFill, NS::kTop);
    Passive(band);
    if (spec.twoPaneListWidth > 0 && !BuildTwoPaneBody(col, static_cast<float>(spec.twoPaneListWidth), out)) return false;

    out.root = root;
    out.column = col;
    out.buttonRow = row;
    out.fill = fill;
    out.window = winBox;
    return true;
}

}  // namespace ui::native_window_frame
