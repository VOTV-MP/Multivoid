// ui/native_dialog.cpp -- see ui/native_dialog.h. The look is the game's "Attention" window, the save screen's
// canvas_saveMessage in ui_saveSlots_C (measured from its widget tree): a 0.5-black scrim, a window filled with
// inst_uiBackground and framed by inst_uiBorder, a 60-high title band (font_ui 32, white, centred, its own inner frame), the
// message in font_ui 16, and plain 200x100 buttons whose tops sit 50 above the window's bottom edge, so only their lower half
// shows, hanging 50 below the frame. The window and the button row are two slots of one overlay: the row is the first slot,
// bottom-aligned, so the window paints over its upper half. The window's fill image is Visible, so it takes the pointer
// everywhere inside the window and the hidden half of a button is never hovered or pressed (a click on the window's bottom,
// over a text or a check's label, would otherwise reach a button, which can be Download); the lower half, outside the
// window's rect, takes it. Above the fill only the check buttons, the (?) marks and the scroll box take the pointer; every
// other part of the window is Passive or Inert. A check with `bar` is drawn last, in one framed band at the window's bottom,
// as the game's check row is; the others stand under the message.

#include "ui/native_dialog.h"

#include "coop/dev/native_dialog_drill.h"   // the drill's red-arm seam
#include "coop/text/utf8_codec.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_surface.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace ui::native_dialog {
namespace {

namespace NS = ui::native_screen;
namespace NR = ui::native_screen_rows;
namespace SF = ui::native_surface;
namespace SB = ue_wrap::slate_brush;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace GT = ue_wrap::game_thread;

constexpr float kTitleBandPx = 60.f;   // Attention: the title band's height
constexpr float kTitleMarginPx = 10.f; // the title's margin
constexpr float kFrameInsetPx = 4.f;   // the inner frames' inset from the window's edge (the title's frame, the body)
constexpr float kButtonW = 200.f;      // Attention: the button is 200 x 100 ...
constexpr float kButtonH = 100.f;
constexpr float kOverhangPx = 50.f;    // ... its top 50 above the window's bottom edge, so it hangs 50 below
constexpr float kButtonGapPx = 16.f;   // between the two buttons
constexpr float kLabelTopPx = 25.f;    // a button label's top padding
constexpr float kBodyCapPx = 400.f;    // the message scrolls past this height
constexpr float kBodyMarginPx = 6.f;   // the message's margin
constexpr float kEndPx = 10.f;         // under the last line of a window that has no bar
constexpr float kButtonLabelSidePx = 16.f;  // a button label's padding left and right
constexpr float kBarGapPx = 8.f;       // between the checks above and the bar
constexpr float kBarEdgePx = 4.f;      // the bar's inset from the window's bottom edge (left and right come from the column)
constexpr float kBarPadPx = 9.f;       // above the bar's first line and below its last: 50 around the 32 px picture
constexpr uint8_t kHitTestInvisible = 3;      // ESlateVisibility: this widget and its children take no pointer
constexpr uint8_t kSelfHitTestInvisible = 4;  // ... this widget takes none, its children still do
constexpr float kCheckLeftPx = 7.f;    // a check line's left edge past the body's inset (the game's checkbox sits at x 11)
constexpr float kCheckGapPx = 8.f;     // above each check line, and between a check's parts
constexpr float kMarkGapPx = 6.f;      // between a line's text and its (?)
constexpr float kMarkWidthPx = 32.f;   // the "(?)" at kBodyPx, rounded up
// What a check line gives up of the window's width, so its label's width is the room that is left: the column's two insets, the
// line's left edge, the picture, the gap before the label, the gap before the (?), the (?) and the right margin (99).
constexpr float kChecksReservePx = 2.f * kFrameInsetPx + kCheckLeftPx + NR::kCheckPx + kCheckGapPx + kMarkGapPx + kMarkWidthPx +
                                   kBodyMarginPx;
constexpr int32_t kTitlePx = 32, kBodyPx = 16, kLabelPx = 16;
constexpr int32_t kButtonLabelPx = 24;     // the engine's default text size: Attention's button label sets none

// Attention's own colours, linear as authored: the button label and the check label.
const ue_wrap::FLinearColor kButtonLabelTone{1.f, 0.2f, 0.f, 1.f};
const ue_wrap::FLinearColor kCheckLabelTone{1.f, 0.5f, 0.f, 1.f};

std::wstring W(const std::string& s) { return coop::text::FromUtf8Lossy(s.c_str()); }

struct CheckParts {
    void* button = nullptr;
    void* image = nullptr;
};

struct Shown {
    Spec spec;
    void* root = nullptr;
    std::vector<void*> buttons;      // the widgets, in the order they sit (Back first)
    std::vector<size_t> specIndex;     // buttons[k] answers spec.buttons[specIndex[k]]
    uint32_t appearedMs = 0;         // GetTickCount() right after the surface showed this dialog instance
    bool warnedEarly = false;        // the early-click line was said for this instance
    std::vector<CheckParts> checks;  // checks[k] is spec.checks[k], drawn in the bar or not
    void* window = nullptr;          // the window's fill image: what takes the pointer inside the window
    SF::Handle surface;
};

std::deque<Spec> g_queue;              // game thread
Shown g_cur;                           // game thread; meaningful while g_active
bool g_active = false;
bool g_listening = false;
std::atomic<int> g_count{0};           // the dialog up plus the ones waiting
std::atomic<int> g_posted{0};          // Opens from another thread not yet queued
uint32_t g_ignored = 0;                // game thread: clicks on a button that the appearance rule ignored

void Recount() { g_count.store(static_cast<int>(g_queue.size()) + (g_active ? 1 : 0), std::memory_order_relaxed); }

void Pump();

// The surface's own click: which button, then its answer.
void Answer(size_t specIdx);

// A check's click: the picture flips, then its owner is told the new state. The handler is copied out first: it may open or
// close a dialog, and the one up now is gone when it returns.
void Toggle(size_t k) {
    Check& c = g_cur.spec.checks[k];
    c.on = !c.on;
    NR::SetCheck(g_cur.checks[k].image, c.on);
    const std::function<void(bool)> fn = c.onToggle;
    const bool on = c.on;
    if (fn) fn(on);
}

// The window a click's burst must begin after the dialog's appearance: the system's double-click time, which the drill
// overrides in its own steps. Signed, so that a press made before the appearance (a negative lead) is below any window.
int32_t Window() { return coop::dev::native_dialog_drill::ClickWindowMs(); }

// Whether a click comes too soon: its burst of presses began less than `windowMs` after the dialog appeared. Both times are in
// the clock of GetTickCount (the burst's is the message time of its first press), and the difference is signed, so a press made
// before the dialog and handled after it is too soon, and so is one the hook never saw (an older burst start).
constexpr bool ComesTooSoon(uint32_t burstStartMs, uint32_t appearedMs, int32_t windowMs) {
    return static_cast<int32_t>(burstStartMs - appearedMs) < windowMs;
}
static_assert(ComesTooSoon(900, 1000, 500), "a press made before the dialog answers nothing, whenever it is handled");
static_assert(ComesTooSoon(1499, 1000, 500), "a press within the window answers nothing");
static_assert(!ComesTooSoon(1500, 1000, 500), "a press after the window answers");
static_assert(ComesTooSoon(0xFFFFFF00u, 0x10u, 500), "a press made before the dialog, the clock wrapped between them");
static_assert(!ComesTooSoon(0x200u, 0xFFFFFFF0u, 500), "a press after the window, the clock wrapped between them");

// A click on a button answers only when its burst of presses began at least the window after this dialog instance appeared.
// A dialog replaced under a still pointer (a same-tag Open) can put a different button under a press that was made for the
// widget that stood there, and the order the window procedure handled the messages in cannot say which came first; the press's
// own time can.
void OnClicked(void* widget, void*) {
    if (!g_active) return;
    for (size_t k = 0; k < g_cur.buttons.size(); ++k) {
        if (g_cur.buttons[k] != widget) continue;
        if (!ui::native_keys::LeftPressSeen() ||
            ComesTooSoon(ui::native_keys::LeftBurstStartMs(), g_cur.appearedMs, Window())) {
            ++g_ignored;
            if (!g_cur.warnedEarly) {
                g_cur.warnedEarly = true;
                UE_LOGI("native_dialog: a click on a button of '%s' came within the double-click time of the dialog's "
                        "appearance -- ignored", g_cur.spec.tag.c_str());
            }
            return;
        }
        Answer(g_cur.specIndex[k]);
        return;
    }
    for (size_t k = 0; k < g_cur.checks.size(); ++k)
        if (g_cur.checks[k].button == widget) { Toggle(k); return; }
}

// Escape answers the Back button, Enter the Confirm button; a lone button answers both. A dialog that turned Enter off
// answers nothing to it: the key is consumed by the surface all the same.
void OnKey(SF::Key key) {
    if (!g_active) return;
    if (key == SF::Key::Confirm && !g_cur.spec.enterAnswers) return;
    const std::vector<Button>& b = g_cur.spec.buttons;
    if (b.size() == 1) { Answer(0); return; }
    const Role want = key == SF::Key::Back ? Role::Back : Role::Confirm;
    for (size_t i = 0; i < b.size(); ++i)
        if (b[i].role == want) { Answer(i); return; }
}

void UnbindAll() {
    for (void* b : g_cur.buttons) WC::Unbind(b);
    for (const CheckParts& c : g_cur.checks) WC::Unbind(c.button);
}

// The dialog's pieces taken away, with no handler run.
void Teardown() {
    UnbindAll();
    const SF::Handle h = g_cur.surface;
    g_cur = Shown{};
    g_active = false;
    Recount();
    SF::Hide(h);
}

void Answer(size_t specIdx) {
    std::function<void()> fn = g_cur.spec.buttons[specIdx].onClick;
    Teardown();    // closed first, then the handler runs
    if (fn) fn();
    Pump();
}

// The surface took the dialog away (level travel, the menu going): nothing was answered.
void OnSurfaceReleased() {
    if (!g_active) return;
    UnbindAll();
    std::function<void(Dropped)> dropped = std::move(g_cur.spec.onDropped);
    g_cur = Shown{};
    g_active = false;
    Recount();
    if (dropped) dropped(Dropped::Taken);
    Pump();
}

void* Spawn(const wchar_t* cls, void* outer) { return NS::Spawn(cls, outer); }

// A container that is not a button: it takes no hit itself, the widgets under it still do.
void* Passive(void* container) {
    if (container) E::SetWidgetVisibility(container, kSelfHitTestInvisible);
    return container;
}

// A leaf that is not a button (image, text): it takes no hit.
void* Inert(void* leaf) {
    if (leaf) E::SetWidgetVisibility(leaf, kHitTestInvisible);
    return leaf;
}

void CenterSlot(void* widget, uint8_t h, uint8_t v) {
    U::SetSlotAlign(NS::SlotOf(widget), P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, h, v);
}

// One 9-slice image filling `overlay`, from `material`; with no material a flat tint (the assets did not load).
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

// The game's typeface on a text block that StyleTextBlock dressed; before the tree is shown, as the style is.
void Face(void* textBlock) { U::SetTextTypeface(textBlock, P::name::MenuFontTypeface); }

// A "(?)" in `hbox`, centred on the line, kMarkGapPx from the text. The mark takes the pointer and hovering it shows `help`
// through the widget's own tooltip.
void* AddHelpMark(void* hbox, const std::string& help) {
    void* mark = NS::AddText(hbox, L"(?)", kBodyPx, NS::Dim(), NS::kJustCenter, 0.f);
    if (!mark) return nullptr;
    Face(mark);
    NS::SetHSlot(NS::SlotOf(mark), 0.f, NS::kCenter, NS::kCenter);
    NS::SetSlotPadding(NS::SlotOf(mark), P::off::UHorizontalBoxSlot_Padding, kMarkGapPx, 0.f, 0.f, 0.f);
    E::SetWidgetVisibility(mark, 0);       // Visible: the hover must reach it
    // Each tooltip mints an FText that is kept on purpose (ftext_utils.cpp:106-108), bounded by the dialog's lines.
    if (!E::SetWidgetToolTip(mark, W(help).c_str()))
        UE_LOGW("native_dialog: a tooltip did not set -- its (?) shows nothing on hover");
    return mark;
}

// A text in `hbox` that takes the room of its content (an Auto slot) and wraps at `maxW`, so what sits after it in the row
// sits right after the text. `leftGap` is the padding before it. Null when it did not spawn.
void* AddWrappedText(void* hbox, const std::string& text, int32_t px, const ue_wrap::FLinearColor& tone, uint8_t justify,
                     float maxW, float leftGap) {
    void* box = Spawn(L"SizeBox", hbox);
    void* t = box ? Spawn(P::name::TextBlockClass, box) : nullptr;
    if (!box || !t) return nullptr;
    U::StyleTextBlock(t, px, tone, justify);
    Face(t);
    E::SetWidgetText(t, W(text).c_str());
    U::SetAutoWrapText(t, true);
    U::SetSizeBoxMaxWidth(box, maxW);
    U::SetContent(box, t);
    void* slot = NS::AddHFill(hbox, box, 0.f, NS::kLeft, NS::kCenter);
    NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, leftGap, 0.f, 0.f, 0.f);
    Inert(box);
    return box;
}

// One check's line: [the game's checkbox picture, 32 px][label][(?)], at the left of `col`, `above` px under what is over it
// and `below` px over what follows. False when a widget did not spawn.
bool BuildCheck(void* col, const Check& check, float labelMaxW, float above, float below, CheckParts& out) {
    void* hb = Spawn(L"HorizontalBox", col);
    if (!hb) return false;
    void* vslot = NS::AddVFill(col, hb, 0.f, NS::kLeft, NS::kTop);
    NS::SetSlotPadding(vslot, P::off::UVerticalBoxSlot_Padding, kCheckLeftPx, above, kBodyMarginPx, below);
    Passive(hb);
    NR::Row row;
    row.controls = hb;
    out.button = NR::BuildCheckButton(row, &out.image);
    if (!out.button) return false;
    NR::SetCheck(out.image, check.on);
    if (!AddWrappedText(hb, check.label, kLabelPx, kCheckLabelTone, NS::kJustLeft, labelMaxW, kCheckGapPx)) return false;
    if (!check.help.empty() && !AddHelpMark(hb, check.help)) return false;
    return true;
}

// One plain button of the game's Attention window: 200 wide at least (a long label widens it, with 16 of padding each side),
// 100 high, the label at the engine's default size 24 with a 25 top padding. `gapAfter` is the room kept to the next button's left.
void* BuildButton(void* row, const SB::Art& art, bool haveArt, const Button& spec, float gapAfter) {
    void* box = Spawn(L"SizeBox", row);
    void* btn = box ? Spawn(P::name::ButtonClass, box) : nullptr;
    void* label = btn ? Spawn(P::name::TextBlockClass, btn) : nullptr;
    if (!box || !btn || !label) return nullptr;
    U::SetSizeBoxMinWidth(box, kButtonW);
    U::SetSizeBoxHeight(box, kButtonH);
    if (haveArt) {
        SB::ButtonLook look;
        look.face = art.button;
        look.clickSound = art.clickSound;
        look.rolloverSound = art.rolloverSound;
        SB::SetButtonStyle(btn, look);
    }
    U::StyleTextBlock(label, kButtonLabelPx, kButtonLabelTone, NS::kJustCenter);
    Face(label);
    E::SetWidgetText(label, W(spec.label).c_str());
    U::SetContent(btn, label);
    if (void* cslot = NS::SlotOf(label)) {
        auto* cs = reinterpret_cast<uint8_t*>(cslot);
        *(cs + P::off::UButtonSlot_HAlign) = NS::kCenter;
        *(cs + P::off::UButtonSlot_VAlign) = NS::kCenter;
        NS::SetSlotPadding(cslot, P::off::UButtonSlot_Padding, kButtonLabelSidePx, kLabelTopPx, kButtonLabelSidePx, 0.f);
    }
    U::SetContent(box, btn);
    // A focused button is pressed by Space or Enter: the dialog's keys are the surface's, and the click counts only by pointer.
    *(reinterpret_cast<uint8_t*>(btn) + P::off::UButton_IsFocusable) = 0;
    void* slot = NS::AddHFill(row, box, 0.f, NS::kFill, NS::kFill);
    NS::SetSlotPadding(slot, P::off::UHorizontalBoxSlot_Padding, 0.f, 0.f, gapAfter, 0.f);
    Passive(box);
    return btn;
}

bool Build(Shown& out) {
    const Spec& spec = out.spec;
    SB::Art art;
    const bool haveArt = SB::LoadArt(art);
    if (!haveArt)
        UE_LOGW("native_dialog: the game's brushes did not load (named above) -- '%s' is drawn flat", spec.tag.c_str());

    void* root = nullptr;
    void* ovl = nullptr;
    if (!NS::SpawnTreeRoot(E::GetWorldContext(), root, ovl)) return false;

    // The scrim: it dims what is behind and takes the clicks that miss the window.
    void* scrim = Spawn(L"Image", ovl);
    if (!scrim) return false;
    U::SetImageTintRaw(scrim, ue_wrap::FLinearColor{0.f, 0.f, 0.f, 0.5f});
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

    // The fill is Visible, so it takes the pointer inside the window (the drill's control press builds one Inert, to show that a
    // click on the window then reaches the button under it); with no material it is the flat tint, the same image.
    void* fill = FillImage(win, haveArt ? art.background : nullptr, NS::Panel());
    if (!fill) return false;
    if (coop::dev::native_dialog_drill::WindowTakesPointer() && !E::SetWidgetVisibility(fill, 0)) {
        UE_LOGE("native_dialog: the window's fill of '%s' could not be made Visible -- its buttons' hidden halves would take "
                "the pointer, so the dialog is not shown", spec.tag.c_str());
        return false;
    }
    out.window = fill;
    if (haveArt) FillImage(win, art.border, NS::Border());

    void* col = Spawn(L"VerticalBox", win);
    if (!col) return false;
    U::AddChild(win, col);
    Passive(col);
    CenterSlot(col, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(col), P::off::UOverlaySlot_Padding, kFrameInsetPx, 0.f, kFrameInsetPx, 0.f);

    // The title band: 60 high at the window's top, the title centred with its margin, an inner frame inset 4 from the left,
    // top and right over it. The window's own fill shows through; the band has none.
    void* band = Spawn(L"SizeBox", col);
    void* bandOvl = band ? Spawn(L"Overlay", band) : nullptr;
    if (!band || !bandOvl) return false;
    U::SetSizeBoxHeight(band, kTitleBandPx);
    U::SetContent(band, bandOvl);
    Passive(bandOvl);
    if (haveArt) {
        void* titleFrame = FillImage(bandOvl, art.border, NS::Border());
        if (titleFrame)
            NS::SetSlotPadding(NS::SlotOf(titleFrame), P::off::UOverlaySlot_Padding, 0.f, kFrameInsetPx, 0.f, 0.f);
    }
    if (void* title = NS::AddText(bandOvl, W(spec.title).c_str(), kTitlePx, NS::Text(), NS::kJustCenter, 0.f)) {
        Face(title);
        Inert(title);
        CenterSlot(title, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(NS::SlotOf(title), P::off::UOverlaySlot_Padding, kTitleMarginPx, kTitleMarginPx, kTitleMarginPx,
                           kTitleMarginPx);
    }
    NS::AddVFill(col, band, 0.f, NS::kFill, NS::kTop);
    Passive(band);

    // The message: lines in a scroll box that grows with its text up to the cap.
    void* cap = Spawn(L"SizeBox", col);
    void* scroll = cap ? NS::SpawnScrollBox(cap, nullptr) : nullptr;
    void* lines = scroll ? Spawn(L"VerticalBox", scroll) : nullptr;
    if (!cap || !scroll || !lines) return false;
    U::SetSizeBoxMaxHeight(cap, kBodyCapPx);
    U::SetContent(cap, scroll);
    U::AddChild(scroll, lines);
    size_t plainChecks = 0;
    bool anyBar = false;
    for (const Check& check : spec.checks) {
        if (check.bar) anyBar = true;
        else ++plainChecks;
    }
    // The message ends kEndPx over the window's bottom edge unless a check or the bar follows it.
    void* capSlot = NS::AddVFill(col, cap, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(capSlot, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, plainChecks == 0 && !anyBar ? kEndPx : 0.f);
    Passive(cap);    // the scroll box itself stays Visible: it takes the wheel when the message is taller than the cap
    Passive(lines);
    const float labelMaxW = static_cast<float>(spec.width) - kChecksReservePx;   // a text's widest: the (?) and margins stay free
    for (size_t i = 0; i < spec.body.size(); ++i) {
        const Line& line = spec.body[i];
        const ue_wrap::FLinearColor tone = line.tone == Tone::Body ? NS::Text() : NS::Dim();
        void* slot = nullptr;
        if (line.help.empty()) {
            void* t = NS::AddText(lines, W(line.text).c_str(), kBodyPx, tone, NS::kJustLeft, 0.f);
            if (!t) return false;
            Face(t);
            Inert(t);
            U::SetAutoWrapText(t, true);
            slot = NS::SlotOf(t);
        } else {
            // One left-aligned group: [the text][the (?)]. The text takes its content's width and wraps at the dialog width
            // less the margins, so the (?) sits right after it.
            void* hb = Spawn(L"HorizontalBox", lines);
            if (!hb) return false;
            slot = NS::AddVFill(lines, hb, 0.f, NS::kLeft, NS::kTop);
            Passive(hb);
            if (!AddWrappedText(hb, line.text, kBodyPx, tone, NS::kJustLeft, labelMaxW, 0.f)) return false;
            if (!AddHelpMark(hb, line.help)) return false;
        }
        // The body's margin above the first line, a gap where the tone changes; lines of one tone sit together.
        const bool gap = i > 0 && spec.body[i - 1].tone != line.tone;
        const float above = i == 0 ? kBodyMarginPx : (gap ? 10.f : 0.f);
        NS::SetVSlot(slot, 0.f, line.help.empty() ? NS::kFill : NS::kLeft, NS::kTop);
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kBodyMarginPx, above, kBodyMarginPx, 0.f);
    }
    // The checks: lines under the message, outside the scroll box so they stay in view; the last of those ends kEndPx over the
    // window's edge when no bar follows. A check with `bar` is drawn after them (checks[k] still follows spec.checks[k]).
    out.checks.assign(spec.checks.size(), CheckParts{});
    size_t drawn = 0;
    for (size_t k = 0; k < spec.checks.size(); ++k) {
        if (spec.checks[k].bar) continue;
        const bool last = ++drawn == plainChecks;
        if (!BuildCheck(col, spec.checks[k], labelMaxW, kCheckGapPx, last && !anyBar ? kEndPx : 0.f, out.checks[k])) return false;
    }
    if (anyBar) {
        // The bar: the inner frame over a column of its lines, inset 4 from the window's left, right and bottom edges, kBarPadPx
        // above the first line and below the last. The frame is Inert; the lines are what takes the pointer.
        void* bar = Spawn(L"Overlay", col);
        if (!bar) return false;
        NS::SetSlotPadding(NS::AddVFill(col, bar, 0.f, NS::kFill, NS::kTop), P::off::UVerticalBoxSlot_Padding, 0.f,
                           kBarGapPx, 0.f, kBarEdgePx);
        Passive(bar);
        if (haveArt) FillImage(bar, art.border, NS::Border());
        void* barLines = Spawn(L"VerticalBox", bar);
        if (!barLines) return false;
        U::AddChild(bar, barLines);
        Passive(barLines);
        CenterSlot(barLines, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(NS::SlotOf(barLines), P::off::UOverlaySlot_Padding, 0.f, kBarPadPx, 0.f, kBarPadPx);
        bool first = true;
        for (size_t k = 0; k < spec.checks.size(); ++k) {
            if (!spec.checks[k].bar) continue;
            if (!BuildCheck(barLines, spec.checks[k], labelMaxW, first ? 0.f : kCheckGapPx, 0.f, out.checks[k])) return false;
            first = false;
        }
    }

    // The buttons, into the row the stack holds first: Back at the left, Confirm at the right, kButtonGapPx apart.
    std::vector<size_t> order(spec.buttons.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return spec.buttons[a].role == Role::Back && spec.buttons[b].role != Role::Back; });
    for (size_t k = 0; k < order.size(); ++k) {
        const size_t i = order[k];
        void* btn = BuildButton(row, art, haveArt, spec.buttons[i], k + 1 < order.size() ? kButtonGapPx : 0.f);
        if (!btn) return false;
        out.buttons.push_back(btn);
        out.specIndex.push_back(i);
    }
    out.root = root;
    return true;
}

void Pump() {
    while (!g_active && !g_queue.empty()) {
        if (!SF::ViewportReady()) { Recount(); return; }   // the surface's ready edge asks again
        Shown s;
        s.spec = std::move(g_queue.front());
        g_queue.pop_front();
        if (s.spec.buttons.empty() || s.spec.buttons.size() > 2 || !Build(s)) {
            UE_LOGE("native_dialog: could not build dialog '%s' (%zu buttons) -- dropped", s.spec.tag.c_str(),
                    s.spec.buttons.size());
            Recount();
            if (s.spec.onDropped) s.spec.onDropped(Dropped::Failed);   // told it failed: a reopen would fail again
            continue;
        }
        SF::Callbacks cb;
        cb.onKey = &OnKey;
        cb.onReleased = &OnSurfaceReleased;
        s.surface = SF::Show(s.root, SF::kZDialog, SF::Input::Modal, cb);
        if (!s.surface.valid()) {
            UE_LOGE("native_dialog: the surface refused dialog '%s' -- dropped", s.spec.tag.c_str());
            Recount();
            if (s.spec.onDropped) s.spec.onDropped(Dropped::Failed);
            continue;
        }
        s.appearedMs = static_cast<uint32_t>(::GetTickCount());
        bool bound = true;
        for (void* b : s.buttons)
            bound = WC::BindClicked(b, &OnClicked) && bound;
        for (const CheckParts& c : s.checks) bound = WC::BindClicked(c.button, &OnClicked) && bound;
        if (!bound) UE_LOGE("native_dialog: a button of '%s' could not be bound -- only the keys answer it, and its checks do not flip",
                            s.spec.tag.c_str());
        g_cur = std::move(s);
        g_active = true;
        Recount();
    }
    Recount();
}

void OpenOnGameThread(Spec&& spec) {
    if (!g_listening) {
        g_listening = true;
        SF::AddReadyListener(&Pump);
    }
    if (!spec.tag.empty()) {
        // The same tag replaces: the dialog up is taken away without a handler, a queued one is dropped.
        if (g_active && g_cur.spec.tag == spec.tag) Teardown();
        g_queue.erase(std::remove_if(g_queue.begin(), g_queue.end(),
                                     [&](const Spec& q) { return q.tag == spec.tag; }),
                      g_queue.end());
    }
    g_queue.push_back(std::move(spec));
    Recount();
    Pump();
}

}  // namespace

void Open(Spec spec) {
    if (GT::IsGameThread()) {
        OpenOnGameThread(std::move(spec));
        return;
    }
    g_posted.fetch_add(1, std::memory_order_relaxed);
    GT::Post([s = std::move(spec)]() mutable {
        OpenOnGameThread(std::move(s));
        g_posted.fetch_sub(1, std::memory_order_relaxed);
    });
}

bool IsOpen() { return g_posted.load(std::memory_order_relaxed) > 0 || g_count.load(std::memory_order_relaxed) > 0; }

bool IsOpen(const std::string& tag) {
    if (g_active && g_cur.spec.tag == tag) return true;
    return std::any_of(g_queue.begin(), g_queue.end(), [&](const Spec& q) { return q.tag == tag; });
}

void Close() {
    if (g_active) Teardown();
    Pump();
}

void Close(const std::string& tag) {
    if (g_active && g_cur.spec.tag == tag) Teardown();
    g_queue.erase(std::remove_if(g_queue.begin(), g_queue.end(), [&](const Spec& q) { return q.tag == tag; }), g_queue.end());
    Recount();
    Pump();
}

bool IsShown() { return g_active && SF::IsShown(g_cur.surface); }

void* ButtonWidget(Role role) {
    if (!g_active) return nullptr;
    for (size_t k = 0; k < g_cur.buttons.size(); ++k)
        if (g_cur.spec.buttons.size() == 1 || g_cur.spec.buttons[g_cur.specIndex[k]].role == role) return g_cur.buttons[k];
    return nullptr;
}

void* CheckWidget(size_t index) { return g_active && index < g_cur.checks.size() ? g_cur.checks[index].button : nullptr; }

void* WindowWidget() { return g_active ? g_cur.window : nullptr; }

bool TakesClicks() {
    if (!g_active) return false;
    if (ComesTooSoon(static_cast<uint32_t>(::GetTickCount()), g_cur.appearedMs, Window())) return false;
    return ui::native_keys::MsSinceLeftPress() >= ::GetDoubleClickTime();
}

uint32_t ClicksIgnored() { return g_ignored; }

}  // namespace ui::native_dialog
