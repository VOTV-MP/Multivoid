// ui/native_dialog.cpp -- see ui/native_dialog.h. The layout is ui_mess_C's (measured from the game's own widget): a
// 0.5-black scrim, a window filled with inst_uiBackground and framed by inst_uiBorder, a 32-high title band, the message,
// and 128x64 buttons whose tops sit 32 above the window's bottom edge. The window and the button row are two slots of one
// overlay: the row is bottom-aligned, so it overlaps the window by layout, and a later overlay slot paints above all of
// the earlier one, so the row is hit-tested first. Only the buttons, the scroll box and the scrim take the pointer;
// every other widget is hit-test invisible.

#include "ui/native_dialog.h"

#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
#include "ue_wrap/engine/slate_brush.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace ui::native_dialog {
namespace {

namespace NS = ui::native_screen;
namespace SF = ui::native_surface;
namespace SB = ue_wrap::slate_brush;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace GT = ue_wrap::game_thread;

constexpr float kTitleBandPx = 32.f;   // ui_mess: the title band's height
constexpr float kButtonW = 128.f;      // ui_mess: each button is 128 x 64 ...
constexpr float kButtonH = 64.f;
constexpr float kOverhangPx = 32.f;    // ... and hangs this far below the window's bottom edge
constexpr float kBodyCapPx = 400.f;    // the message scrolls past this height
constexpr float kSidePx = 14.f;        // the message's side margin, as in the approved frames
constexpr float kLabelSidePx = 28.f;   // a button label's side margin in ui_mess
constexpr float kBottomRoomPx = 48.f;  // under the message: the buttons' overhang and a gap
constexpr uint8_t kHitTestInvisible = 3;      // ESlateVisibility: this widget and its children take no pointer
constexpr uint8_t kSelfHitTestInvisible = 4;  // ... this widget takes none, its children still do
constexpr int32_t kTitlePx = 16, kBodyPx = 12, kLabelPx = 12;

std::wstring W(const std::string& s) { return coop::text::FromUtf8Lossy(s.c_str()); }

struct Shown {
    Spec spec;
    void* root = nullptr;
    std::vector<void*> buttons;      // the widgets, in the order they sit (Back first)
    std::vector<size_t> specIndex;     // buttons[k] answers spec.buttons[specIndex[k]]
    SF::Handle surface;
};

std::deque<Spec> g_queue;              // game thread
Shown g_cur;                           // game thread; meaningful while g_active
bool g_active = false;
bool g_listening = false;
std::atomic<int> g_count{0};           // the dialog up plus the ones waiting
std::atomic<int> g_posted{0};          // Opens from another thread not yet queued

void Recount() { g_count.store(static_cast<int>(g_queue.size()) + (g_active ? 1 : 0), std::memory_order_relaxed); }

void Pump();

// The surface's own click: which button, then its answer.
void Answer(size_t specIdx);

void OnClicked(void* widget, void*) {
    if (!g_active) return;
    for (size_t k = 0; k < g_cur.buttons.size(); ++k)
        if (g_cur.buttons[k] == widget) { Answer(g_cur.specIndex[k]); return; }
}

// Escape answers the Back button, Enter the Confirm button; a lone button answers both.
void OnKey(SF::Key key) {
    if (!g_active) return;
    const std::vector<Button>& b = g_cur.spec.buttons;
    if (b.size() == 1) { Answer(0); return; }
    const Role want = key == SF::Key::Back ? Role::Back : Role::Confirm;
    for (size_t i = 0; i < b.size(); ++i)
        if (b[i].role == want) { Answer(i); return; }
}

// The dialog's pieces taken away, with no handler run.
void Teardown() {
    for (void* b : g_cur.buttons) WC::Unbind(b);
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
    for (void* b : g_cur.buttons) WC::Unbind(b);
    std::function<void()> dropped = std::move(g_cur.spec.onDropped);
    g_cur = Shown{};
    g_active = false;
    Recount();
    if (dropped) dropped();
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

void* BuildButton(void* row, const SB::Art& art, bool haveArt, const Button& spec) {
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
    U::StyleTextBlock(label, kLabelPx, NS::BtnLabel(), NS::kJustCenter);
    E::SetWidgetText(label, W(spec.label).c_str());
    U::SetContent(btn, label);
    if (void* cslot = NS::SlotOf(label)) {
        auto* cs = reinterpret_cast<uint8_t*>(cslot);
        *(cs + P::off::UButtonSlot_HAlign) = NS::kCenter;
        *(cs + P::off::UButtonSlot_VAlign) = NS::kCenter;
        NS::SetSlotPadding(cslot, P::off::UButtonSlot_Padding, kLabelSidePx, 6.f, kLabelSidePx, 6.f);
    }
    U::SetContent(box, btn);
    NS::AddHFill(row, box, 0.f, NS::kFill, NS::kFill);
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

    // The stack: a fixed width, in the middle of the screen, an Overlay of two slots: the window and the button row. An
    // Overlay paints each later slot above everything the earlier one drew, so the row is above the window's deep
    // descendants for the pointer (a box panel paints its children from one layer and the deepest wins the hit).
    // The window's slot keeps the overhang's room above and below, so the window sits where it would with nothing hanging.
    void* winBox = Spawn(L"SizeBox", ovl);
    void* stack = winBox ? Spawn(L"Overlay", winBox) : nullptr;
    void* win = stack ? Spawn(L"Overlay", stack) : nullptr;
    if (!winBox || !stack || !win) return false;
    U::SetSizeBoxWidth(winBox, static_cast<float>(spec.width));
    U::SetContent(winBox, stack);
    U::AddChild(ovl, winBox);
    CenterSlot(winBox, NS::kCenter, NS::kCenter);
    U::AddChild(stack, win);
    CenterSlot(win, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(win), P::off::UOverlaySlot_Padding, 0.f, kOverhangPx, 0.f, kOverhangPx);
    Passive(winBox);
    Passive(stack);
    Passive(win);

    FillImage(win, haveArt ? art.background : nullptr, NS::Panel());
    if (haveArt) FillImage(win, art.border, NS::Border());

    void* col = Spawn(L"VerticalBox", win);
    if (!col) return false;
    U::AddChild(win, col);
    Passive(col);
    CenterSlot(col, NS::kFill, NS::kFill);
    NS::SetSlotPadding(NS::SlotOf(col), P::off::UOverlaySlot_Padding, NS::kNativeRingPx, NS::kNativeRingPx,
                       NS::kNativeRingPx, NS::kNativeRingPx);

    // The title band.
    void* band = Spawn(L"SizeBox", col);
    void* bandOvl = band ? Spawn(L"Overlay", band) : nullptr;
    if (!band || !bandOvl) return false;
    U::SetSizeBoxHeight(band, kTitleBandPx);
    U::SetContent(band, bandOvl);
    Passive(bandOvl);
    FillImage(bandOvl, haveArt ? art.background : nullptr, NS::Panel());
    if (void* title = NS::AddText(bandOvl, W(spec.title).c_str(), kTitlePx, NS::Hover(), NS::kJustCenter, 0.f)) {
        Inert(title);
        CenterSlot(title, NS::kFill, NS::kCenter);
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
    NS::AddVFill(col, cap, 0.f, NS::kFill, NS::kTop);
    Passive(cap);    // the scroll box itself stays Visible: it takes the wheel when the message is taller than the cap
    Passive(lines);
    for (size_t i = 0; i < spec.body.size(); ++i) {
        const Line& line = spec.body[i];
        void* t = NS::AddText(lines, W(line.text).c_str(), kBodyPx, line.tone == Tone::Body ? NS::Text() : NS::Dim(),
                              NS::kJustCenter, 0.f);
        if (!t) return false;
        Inert(t);
        U::SetAutoWrapText(t, true);
        // A gap where the tone changes and above the first line; lines of one tone sit together.
        const bool gap = i == 0 || spec.body[i - 1].tone != line.tone;
        void* slot = NS::SlotOf(t);
        NS::SetVSlot(slot, 0.f, NS::kFill, NS::kTop);
        NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kSidePx, gap ? 10.f : 0.f, kSidePx, 0.f);
    }
    void* room = Spawn(L"SizeBox", col);
    if (!room) return false;
    U::SetSizeBoxHeight(room, kBottomRoomPx);
    NS::AddVFill(col, room, 0.f, NS::kFill, NS::kTop);
    Inert(room);    // a childless leaf: nothing in it is a button

    // The buttons: the stack's second slot, centred and bottom-aligned, taller than the window's bottom margin so it
    // covers the window's last overhang px and hangs the rest below. A later slot, it is drawn over the window and
    // hit-tested before it. The Back button sits left of the Confirm one.
    void* row = Spawn(L"HorizontalBox", stack);
    if (!row) return false;
    U::AddChild(stack, row);
    CenterSlot(row, NS::kCenter, NS::kBottom);
    Passive(row);
    std::vector<size_t> order(spec.buttons.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return spec.buttons[a].role == Role::Back && spec.buttons[b].role != Role::Back; });
    for (size_t i : order) {
        void* btn = BuildButton(row, art, haveArt, spec.buttons[i]);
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
            if (s.spec.onDropped) s.spec.onDropped();   // never answered: its owner is told once, as at a level travel
            continue;
        }
        SF::Callbacks cb;
        cb.onKey = &OnKey;
        cb.onReleased = &OnSurfaceReleased;
        s.surface = SF::Show(s.root, SF::kZDialog, SF::Input::Modal, cb);
        if (!s.surface.valid()) {
            UE_LOGE("native_dialog: the surface refused dialog '%s' -- dropped", s.spec.tag.c_str());
            Recount();
            if (s.spec.onDropped) s.spec.onDropped();
            continue;
        }
        bool bound = true;
        for (void* b : s.buttons) bound = WC::BindClicked(b, &OnClicked) && bound;
        if (!bound) UE_LOGE("native_dialog: a button of '%s' could not be bound -- only the keys answer it", s.spec.tag.c_str());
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

}  // namespace ui::native_dialog
