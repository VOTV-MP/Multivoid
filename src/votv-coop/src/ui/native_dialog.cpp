// ui/native_dialog.cpp -- see ui/native_dialog.h. The window is ui/native_window_frame's (the game's "Attention" window: its
// scrim, frame, title band and hanging buttons); this file puts the message in font_ui 16 into the frame's column, the checks
// under it, and the buttons into its row. A click on the window's bottom, over a text or a check's label, would reach a
// button (which can be Download) were the frame's fill not Visible. Above the fill only the check buttons, the (?) marks and the
// scroll box take the pointer; every other part of the window is Passive or Inert. A check with `bar` is drawn last, in one
// framed band at the window's bottom, as the game's check row is; the others stand under the message.

#include "ui/native_dialog.h"

#include "coop/dev/native_dialog_drill.h"   // the drill's red-arm seam
#include "coop/dev/report_window_drill.h"   // another drill's red-arm seam
#include "coop/text/utf8_codec.h"
#include "ui/native_keys.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/native_surface.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/size_box_limits.h"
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
namespace WF = ui::native_window_frame;
namespace U  = ue_wrap::umg;
namespace E  = ue_wrap::engine;
namespace P  = ue_wrap::profile;
namespace WC = ue_wrap::widget_click;
namespace GT = ue_wrap::game_thread;

using WF::kBodyPx;
using WF::kButtonGapPx;
using WF::kFrameInsetPx;
using WF::kMarkGapPx;
using WF::kEndPx;
using WF::kMarkWidthPx;
using WF::AddHelpMark;
using WF::CenterSlot;
using WF::Face;
using WF::FillImage;
using WF::Inert;
using WF::Passive;

constexpr float kBodyCapPx = 400.f;    // the message scrolls past this height
constexpr float kBodyMarginPx = 6.f;   // the message's margin
constexpr float kBarGapPx = 8.f;       // between the checks above and the bar
constexpr float kBarEdgePx = 4.f;      // the bar's inset from the window's bottom edge (left and right come from the column)
constexpr float kBarPadPx = 9.f;       // above the bar's first line and below its last: 50 around the 32 px picture
constexpr float kCheckLeftPx = 7.f;    // a check line's left edge past the body's inset (the game's checkbox sits at x 11)
constexpr float kCheckGapPx = 8.f;     // above each check line, and between a check's parts
// What a check line gives up of the window's width, so its label's width is the room that is left: the column's two insets, the
// line's left edge, the picture, the gap before the label, the gap before the (?), the (?) and the right margin (99).
constexpr float kChecksReservePx = 2.f * kFrameInsetPx + kCheckLeftPx + NR::kCheckPx + kCheckGapPx + kMarkGapPx + kMarkWidthPx +
                                   kBodyMarginPx;
constexpr int32_t kLabelPx = 16;

// Attention's own colour, linear as authored: the check label.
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

// The button that stands for `want`: its own, except that a lone keyed button stands for Back and for Confirm alike.
// b.size() when there is none.
size_t ButtonOf(const std::vector<Button>& b, Role want) {
    size_t own = b.size(), keyed = 0, lone = b.size();
    for (size_t i = 0; i < b.size(); ++i) {
        if (b[i].role == want && own == b.size()) own = i;
        if (b[i].role != Role::Aside) {
            ++keyed;
            lone = i;
        }
    }
    return want != Role::Aside && keyed == 1 ? lone : own;
}

// Escape answers the Back button, Enter the Confirm button, a lone keyed button both, and no key an Aside one. A dialog that
// turned Enter off answers nothing to it: the key is consumed by the surface all the same.
void OnKey(SF::Key key) {
    if (!g_active) return;
    if (key == SF::Key::Confirm && !g_cur.spec.enterAnswers) return;
    // The report_window_drill's red arm: Enter goes to the Aside button, when the dialog has one.
    if (key == SF::Key::Confirm && coop::dev::report_window_drill::Disabled(coop::dev::report_window_drill::Fix::AsideUnkeyed))
        for (size_t a = 0; a < g_cur.spec.buttons.size(); ++a)
            if (g_cur.spec.buttons[a].role == Role::Aside) {
                Answer(a);
                return;
            }
    const size_t i = ButtonOf(g_cur.spec.buttons, key == SF::Key::Back ? Role::Back : Role::Confirm);
    if (i < g_cur.spec.buttons.size()) Answer(i);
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

bool Build(Shown& out) {
    const Spec& spec = out.spec;
    WF::Spec fs;
    fs.title = spec.title;
    fs.width = spec.width;
    fs.tag = spec.tag.c_str();
    fs.fillTakesPointer = coop::dev::native_dialog_drill::WindowTakesPointer();
    WF::Frame frame;
    if (!WF::Build(fs, frame)) return false;
    void* const col = frame.column;
    out.window = frame.fill;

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
        if (frame.haveArt) FillImage(bar, frame.art.border, NS::Border());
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

    // The buttons, into the row the stack holds first: Back, Aside, Confirm from the left, kButtonGapPx apart.
    std::vector<size_t> order(spec.buttons.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    const auto rank = [](Role r) { return r == Role::Back ? 0 : r == Role::Aside ? 1 : 2; };
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return rank(spec.buttons[a].role) < rank(spec.buttons[b].role); });
    for (size_t k = 0; k < order.size(); ++k) {
        const size_t i = order[k];
        void* btn = WF::AddButton(frame, spec.buttons[i].label, k + 1 < order.size() ? kButtonGapPx : 0.f);
        if (!btn) return false;
        out.buttons.push_back(btn);
        out.specIndex.push_back(i);
    }
    out.root = frame.root;
    return true;
}

void Pump() {
    while (!g_active && !g_queue.empty()) {
        if (!SF::ViewportReady()) { Recount(); return; }   // the surface's ready edge asks again
        Shown s;
        s.spec = std::move(g_queue.front());
        g_queue.pop_front();
        if (s.spec.buttons.empty() || s.spec.buttons.size() > 3 || !Build(s)) {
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
    const size_t want = ButtonOf(g_cur.spec.buttons, role);
    for (size_t k = 0; k < g_cur.buttons.size(); ++k)
        if (g_cur.specIndex[k] == want) return g_cur.buttons[k];
    return nullptr;
}

void* CheckWidget(size_t index) { return g_active && index < g_cur.checks.size() ? g_cur.checks[index].button : nullptr; }

bool CheckOn(size_t index) { return g_active && index < g_cur.spec.checks.size() && g_cur.spec.checks[index].on; }

void* WindowWidget() { return g_active ? g_cur.window : nullptr; }

std::vector<std::string> BodyTexts() {
    std::vector<std::string> out;
    if (!g_active) return out;
    for (const Line& line : g_cur.spec.body) out.push_back(line.text);
    return out;
}

bool TakesClicks() {
    if (!g_active) return false;
    if (ComesTooSoon(static_cast<uint32_t>(::GetTickCount()), g_cur.appearedMs, Window())) return false;
    return ui::native_keys::MsSinceLeftPress() >= ::GetDoubleClickTime();
}

uint32_t ClicksIgnored() { return g_ignored; }

}  // namespace ui::native_dialog
