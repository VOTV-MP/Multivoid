// ui/server_browser_grip.cpp -- see ui/server_browser_grip.h.

#include "ui/server_browser_grip.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace ui::server_browser_grip {
namespace {

namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace WC = ue_wrap::widget_click;

using NS::kFill;
using NS::kBottom;
using NS::Spawn;

// The list's height is explicit, not the VerticalBox's leftover slack: with a Fill slot the box
// allotted the ScrollBox more than the window had left, so the list overflowed upward and its
// first row drew clipped under the header. Everything in the left column comes out of this
// number: the master tabs at 38 plus the kit's 2 px list gap, two grid rows at 46 plus their
// gaps, Back at 48 and two 6 px separations is about 200, and the body is about 606; the fit
// probe reads what is left over. The list takes every unit the window grew by.
constexpr float kListH = 396.f;
// The resize grip, the window's bottom right corner: the area that takes the press, and its inset
// from the frame's outer edge.
constexpr float kGripPx    = 18.f;
constexpr float kGripInset = 2.f;

void* g_frame   = nullptr;   // the window's frame
void* g_listBox = nullptr;   // the list's SizeBox: its height is the window's less the rest
void* g_scrimW  = nullptr;   // the full-screen scrim, the screen's size
void* g_grip    = nullptr;   // the resize grip's button, bottom right: the source of the drag's press and release
NS::FitProbe* g_fit = nullptr;
// The window's size, in Slate units: read from the config once, then the player's drag. Kept
// across menu instances, so a rebuilt browser opens at the size it was left at.
float g_winW = 0.f, g_winH = 0.f;
// A drag of the grip: where it started (the cursor, in widget space; the window's size), and the
// widget space's pixels per Slate unit, read off the frame when it started.
bool  g_dragging = false;
// The window lost the keyboard or the app lost activation (written by the window procedure, read on the game thread): the
// release of a held button is then never delivered to the grip, so the drag ends where it is.
std::atomic<bool> g_focusLost{false};
uint32_t g_dragSteps = 0;   // UpdateDrag runs, for the resize drill: it waits for one after the pointer's last stop
long  g_dragX0 = 0, g_dragY0 = 0;
float g_dragW0 = 0.f, g_dragH0 = 0.f, g_dragScale = 1.f;
float g_dragMaxW = 0.f, g_dragMaxH = 0.f;   // the screen's size, read once when the drag starts
// The size has not been held to the screen since the window was built or shown: the screen's layout is not there to read on
// the build tick or the first of a showing, so it is tried each tick until it measures.
bool  g_screenPending = false;
bool  g_applyPending = false;   // the size changed under an open window (Reload): written to the widgets on the next live tick

// The screen's size in Slate units: the scrim fills it. False when it has no laid-out rect to read.
bool ScreenSize(float& w, float& h) {
    ue_wrap::FVector2D sz{};
    if (!g_scrimW || !U::WidgetLocalSize(g_scrimW, sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
    w = sz.X; h = sz.Y;
    return true;
}

// `v` held between the least and `ceiling`, the least giving way to a screen smaller than it: a window never outgrows the
// screen on an axis, whatever the least says, or its corner and Back could not be reached.
float Held(float v, float least, float ceiling) {
    return std::clamp(v, (std::min)(least, ceiling), ceiling);
}

// The size in force: the frame, and the list's height, which takes every unit the window grew by.
void ApplyWindowSize() {
    if (g_frame) {
        U::SetSizeBoxWidth(g_frame, g_winW);
        U::SetSizeBoxHeight(g_frame, g_winH);
    }
    if (g_listBox) U::SetSizeBoxHeight(g_listBox, kListH + (g_winH - kWindowH));
    if (g_fit) g_fit->SetWindowH(g_winH);
}

void SaveWindowSize() {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%ld", static_cast<long>(g_winW + 0.5f));
    const auto w = coop::config::SetValue(::coop::config_registry::rows::browser_width, buf);
    std::snprintf(buf, sizeof(buf), "%ld", static_cast<long>(g_winH + 0.5f));
    const auto h = coop::config::SetValue(::coop::config_registry::rows::browser_height, buf);
    // The cursor beside the frame's corner: a drag that tracks ends with the two together, to
    // within the grip's own offset from the corner (or apart where a limit stopped the window).
    long cx = 0, cy = 0;
    ue_wrap::FVector2D tl{}, sz{};
    NS::CursorInWidgetSpace(cx, cy);
    U::WidgetScreenRect(g_frame, tl, sz);
    UE_LOGI("server_browser_native: resized to %.0f x %.0f (%s; cursor %ld,%ld, frame corner "
            "%.0f,%.0f)", g_winW, g_winH,
            (w == coop::config::SetResult::Saved && h == coop::config::SetResult::Saved)
                ? "saved" : "NOT saved; this session only",
            cx, cy, tl.X + sz.X, tl.Y + sz.Y);
}

// The grip's press starts a drag; while the button is held the window follows the cursor; the
// release ends it and saves the size. The window stays centred, so its corner moves half as far as
// its size changes: the size changes by twice the cursor's travel, which keeps the corner under it.
void StartDrag(long cx, long cy) {
    ue_wrap::FVector2D tl{}, sz{};
    if (!U::WidgetScreenRect(g_frame, tl, sz) || sz.X < 1.f || g_winW < 1.f) return;
    g_dragScale = sz.X / g_winW;
    g_dragX0 = cx; g_dragY0 = cy;
    g_dragW0 = g_winW; g_dragH0 = g_winH;
    MaxSize(g_dragMaxW, g_dragMaxH);
    g_focusLost.store(false, std::memory_order_relaxed);   // a loss before the press is not this drag's
    g_dragging = true;
    UE_LOGI("server_browser_native: resize started at %.0f x %.0f (cursor %ld,%ld; frame %.0f,%.0f "
            "+%.0fx%.0f px, %.3f px a unit)", g_winW, g_winH, cx, cy, tl.X, tl.Y, sz.X, sz.Y,
            g_dragScale);
}

// The pointer is read each tick between the press and the release, and only then. The press and the release are the grip
// button's events, but the engine has no event for the pointer's travel while a button is held, so the window follows by
// a read of where the pointer is: the one legitimate poll left on this screen.
void UpdateDrag() {
    long cx = 0, cy = 0;
    if (!NS::CursorInWidgetSpace(cx, cy) || g_dragScale <= 0.f) return;
    ++g_dragSteps;
    const float w = Held(g_dragW0 + 2.f * static_cast<float>(cx - g_dragX0) / g_dragScale, kWindowW, g_dragMaxW);
    const float h = Held(g_dragH0 + 2.f * static_cast<float>(cy - g_dragY0) / g_dragScale, kWindowH, g_dragMaxH);
    // Whole units, and only on a change: each write is a reflected call and a layout pass.
    const float rw = std::floor(w), rh = std::floor(h);
    if (rw == g_winW && rh == g_winH) return;
    g_winW = rw; g_winH = rh;
    ApplyWindowSize();
}

// The grip button's own press, where the pointer landed, and its release, wherever the pointer ended: Slate raises the
// release to the button that took the press even when the pointer has left it.
void OnGripPressed(void* widget, void* /*params*/) {
    long cx = 0, cy = 0;
    if (widget == g_grip && !g_dragging && NS::CursorInWidgetSpace(cx, cy)) StartDrag(cx, cy);
}

void OnGripReleased(void* widget, void* /*params*/) {
    if (widget == g_grip) EndDrag();
}

// The grip: small squares in three steps rising to the corner, the usual resize mark, drawn from tinted rects like the
// rows' padlock, under a flat UButton whose press and release are the drag's. Bound before it is placed, so a refused bind
// leaves nothing half-built. Returns the button, null when the grip could not be built.
void* BuildGrip(void* frame) {
    void* box = frame ? Spawn(L"SizeBox", frame) : nullptr;
    void* btn = box ? Spawn(L"Button", box) : nullptr;
    void* ovl = btn ? Spawn(L"Overlay", btn) : nullptr;
    if (!ovl) return nullptr;
    U::SetSizeBoxWidth(box, kGripPx);
    U::SetSizeBoxHeight(box, kGripPx);
    // {left, top} of each 3x3 square in the 18x18 box, the last row and column 1 unit in from its
    // right and bottom edges.
    const float kDots[6][2] = {{14.f, 6.f}, {10.f, 10.f}, {14.f, 10.f},
                               {6.f, 14.f}, {10.f, 14.f}, {14.f, 14.f}};
    for (const auto& d : kDots) {
        void* img = Spawn(L"Image", ovl);
        if (!img) return nullptr;
        U::SetImageTintRaw(img, NS::Dim());
        E::SetWidgetVisibility(img, 3);   // HitTestInvisible
        if (void* s = U::AddChild(ovl, img)) {
            U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, kFill, kFill);
            NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, d[0], d[1],
                               kGripPx - d[0] - 3.f, kGripPx - d[1] - 3.f);
        }
    }
    // The button takes the dots as its one child, flat, and the SizeBox takes the button.
    if (!U::WrapFlat(btn, ovl) || !U::SetContent(box, btn)) return nullptr;
    if (!WC::BindDelegate(btn, L"OnPressed", &OnGripPressed) || !WC::BindDelegate(btn, L"OnReleased", &OnGripReleased)) {
        WC::Unbind(btn);
        return nullptr;
    }
    // Added after the column, so it draws over the status pane's corner.
    void* s = U::AddChild(frame, box);
    if (!s) {
        WC::Unbind(btn);
        return nullptr;
    }
    U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kRight, kBottom);
    NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 0.f, 0.f, kGripInset, kGripInset);
    return btn;
}

}  // namespace

void LoadSize() {
    if (g_winW > 0.f) return;
    const long w = coop::config::ResolveInt(::coop::config_registry::rows::browser_width);
    const long h = coop::config::ResolveInt(::coop::config_registry::rows::browser_height);
    g_winW = (std::max)(kWindowW, static_cast<float>(w));
    g_winH = (std::max)(kWindowH, static_cast<float>(h));
}

void Reload() {
    g_winW = 0.f;
    LoadSize();
    // Only the numbers here: the caller may be a world change, whose widgets are about to die. The next live tick writes them.
    g_applyPending = true;
    g_screenPending = true;
}

float Width()  { return g_winW; }
float Height() { return g_winH; }

void Build(void* shellOverlay, void* frame, void* listBox, void* scrim, NS::FitProbe& fit) {
    WC::Unbind(g_grip);   // a build that rebuilds the screen on the same menu leaves no event row behind
    g_frame = frame;
    g_listBox = listBox;
    g_scrimW = scrim;
    g_fit = &fit;
    g_grip = BuildGrip(shellOverlay);   // cosmetic if absent: the window keeps its size
    g_screenPending = true;
    ApplyWindowSize();
}

void Forget() {
    // The event rows go with the pointer: a row left in the table would keep answering for a widget that died with its menu.
    WC::Unbind(g_grip);
    g_frame = nullptr; g_listBox = nullptr; g_scrimW = nullptr; g_grip = nullptr;
    g_dragging = false;
}

void* Box() { return g_grip; }

// The largest the window may be: the screen it sits on, in the same Slate units. Unmeasured, only the config row's own
// ceiling holds.
void MaxSize(float& maxW, float& maxH) {
    maxW = 7680.f; maxH = 4320.f;
    float sw = 0.f, sh = 0.f;
    if (ScreenSize(sw, sh)) { maxW = sw; maxH = sh; }
}

void OnShown() { g_screenPending = true; }

void Tick() {
    if (g_applyPending && !g_dragging) {
        g_applyPending = false;
        ApplyWindowSize();
    }
    // A drag holds the size itself, and a screen not yet laid out has nothing to hold it to.
    float sw = 0.f, sh = 0.f;
    if (!g_screenPending || g_dragging || !ScreenSize(sw, sh)) return;
    g_screenPending = false;
    const float w = Held(g_winW, kWindowW, sw), h = Held(g_winH, kWindowH, sh);
    if (w == g_winW && h == g_winH) return;
    UE_LOGI("server_browser_native: the saved size %.0f x %.0f is past the %.0f x %.0f screen -- window held to %.0f x %.0f "
            "(the rows keep the saved size until the next drag)", g_winW, g_winH, sw, sh, w, h);
    g_winW = w; g_winH = h;
    ApplyWindowSize();
}

bool Dragging() { return g_dragging; }
uint32_t DragSteps() { return g_dragSteps; }

void EndDrag() {
    if (!g_dragging) return;
    g_dragging = false;
    SaveWindowSize();
}

void OnWindowMessage(unsigned msg, uintptr_t wParam) {
    if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && wParam == 0)) g_focusLost.store(true, std::memory_order_relaxed);
}

void Follow() {
    if (!g_dragging) return;
    if (g_focusLost.exchange(false, std::memory_order_relaxed)) EndDrag();
    else UpdateDrag();
}

}  // namespace ui::server_browser_grip
