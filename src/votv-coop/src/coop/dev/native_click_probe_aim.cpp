// coop/dev/native_click_probe_aim.cpp -- see coop/dev/native_click_probe_aim.h for WHY.
//
// The button sits in a 16x16 SizeBox at the bottom-left of the browser window's column (a vertical box) and stays where the
// layout puts it. Once it has laid out, the mapping's inputs and the current mapping at three client points are logged, then
// the aim every drill uses walks the pointer onto the button and one press and release is posted.

#include "coop/dev/native_click_probe_aim.h"

#include "coop/dev/drill_cursor.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::native_click_probe_aim {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace PC = coop::dev::posted_click;
namespace WC = ue_wrap::widget_click;
namespace NS = ui::native_screen;
using ue_wrap::FVector2D;
using ue_wrap::ParamFrame;

constexpr float kBtnUnits = 16.f;
constexpr int   kLayoutBound = 120;   // ticks for the button to lay out
constexpr int   kHoverTicks = 8;      // Slate raises the hover on its own tick after a move
constexpr int   kAimBound = 300;
constexpr int   kHandledBound = 200;
constexpr float kIdentityTol = 0.5f;  // pixels: abs minus the client origin against the client point

// The mapping's inputs, read once.
struct Inputs {
    bool      client = false;
    long      cw = 0, ch = 0;        // GetClientRect
    long      ox = 0, oy = 0;        // the client origin on the desktop
    bool      vp = false;
    FVector2D vpSize{};              // WidgetLayoutLibrary.GetViewportSize
    bool      scale = false;
    float     uiScale = 0.f;         // WidgetLayoutLibrary.GetViewportScale
    bool      geom = false;          // the viewport widget's geometry was read
    bool      geomIsRoot = false;    // ...from the top ancestor of the panel, since the viewport widget was not reachable
    FVector2D gTl{}, gAbs{}, gLocal{};
    bool      toViewport = false;    // AbsoluteToViewport resolved with the parameter names below
};

enum class Ph { Idle, Layout, Aim, Hover, Up, Handled, Done };

Inputs      g_in;
Ph          g_ph = Ph::Idle;
void*       g_panel = nullptr;
void*       g_box = nullptr;
void*       g_btn = nullptr;
const char* g_why = "";
int         g_waited = 0;
int         g_clicks = 0, g_hovers = 0;
int         g_clicksBefore = 0, g_hoversBefore = 0;
PC::Aim     g_aim;
FVector2D   g_colTl{}, g_colSz{}, g_btnTl0{}, g_btnSz{};
float       g_scale = 0.f;
bool        g_identity = false;   // the current mapping is the identity at all three sampled client points
bool        g_hov = false;
bool        g_clicked = false;

// AbsoluteToViewport, resolved once.
void*          g_slateCdo = nullptr;
void*          g_a2vFn = nullptr;
const wchar_t* g_a2vIn = nullptr;
const wchar_t* g_a2vPixel = nullptr;
const wchar_t* g_a2vView = nullptr;

void OnClicked(void* /*widget*/, void* /*params*/) { ++g_clicks; }
void OnHovered(void* /*widget*/, void* /*params*/) { ++g_hovers; }

void* LibFn(const wchar_t* cls, const wchar_t* fn, void** cdoOut) {
    void* cdo = R::FindClassDefaultObject(cls);
    if (!cdo) return nullptr;
    void* f = R::FindDispatchFunction(R::ClassOf(cdo), fn, nullptr);
    if (f) *cdoOut = cdo;
    return f;
}

const wchar_t* FirstParam(ParamFrame& f, const wchar_t* a, const wchar_t* b) {
    return f.ParamOffset(a) >= 0 ? a : (f.ParamOffset(b) >= 0 ? b : nullptr);
}

bool ViewportSize(void* ctx, FVector2D& out) {
    void* cdo = nullptr;
    void* fn = LibFn(L"WidgetLayoutLibrary", L"GetViewportSize", &cdo);
    if (!fn) return false;
    ParamFrame f(fn);
    if (f.ParamOffset(L"WorldContextObject") < 0 || f.ParamOffset(L"ReturnValue") < 0) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    if (!ue_wrap::Call(cdo, f)) return false;
    out = f.Get<FVector2D>(L"ReturnValue");
    return true;
}

bool ViewportScale(void* ctx, float& out) {
    void* cdo = nullptr;
    void* fn = LibFn(L"WidgetLayoutLibrary", L"GetViewportScale", &cdo);
    if (!fn) return false;
    ParamFrame f(fn);
    if (f.ParamOffset(L"WorldContextObject") < 0 || f.ParamOffset(L"ReturnValue") < 0) return false;
    f.Set<void*>(L"WorldContextObject", ctx);
    if (!ue_wrap::Call(cdo, f)) return false;
    out = f.Get<float>(L"ReturnValue");
    return true;
}

// The viewport widget's cached geometry (WidgetLayoutLibrary.GetViewportWidgetGeometry), carried as an opaque span between the
// frames exactly as umg_build's WidgetScreenRect does: its size is the offset of the parameter after the geometry in
// LocalToAbsolute's frame.
bool ViewportGeometry(void* ctx, Inputs& in) {
    void* wCdo = nullptr;
    void* sCdo = nullptr;
    void* geomFn = LibFn(L"WidgetLayoutLibrary", L"GetViewportWidgetGeometry", &wCdo);
    void* absFn = LibFn(L"SlateBlueprintLibrary", L"LocalToAbsolute", &sCdo);
    void* sizeFn = LibFn(L"SlateBlueprintLibrary", L"GetAbsoluteSize", &sCdo);
    void* localFn = LibFn(L"SlateBlueprintLibrary", L"GetLocalSize", &sCdo);
    if (!geomFn || !absFn || !sizeFn || !localFn) return false;
    ParamFrame abs(absFn);
    const int32_t bytes = abs.ParamOffset(L"LocalCoordinate");
    if (bytes <= 0) return false;
    ParamFrame g(geomFn);
    if (g.ParamOffset(L"WorldContextObject") < 0 || !g.Set<void*>(L"WorldContextObject", ctx) || !ue_wrap::Call(wCdo, g))
        return false;
    std::vector<uint8_t> blob(static_cast<size_t>(bytes), 0);
    if (!g.GetRaw(L"ReturnValue", blob.data(), bytes)) return false;
    const auto size = [&](void* fn, FVector2D& out) {
        ParamFrame s(fn);
        if (s.ParamOffset(L"Geometry") != 0 || s.ParamOffset(L"ReturnValue") != bytes) return false;
        if (!s.SetRaw(L"Geometry", blob.data(), bytes) || !ue_wrap::Call(sCdo, s)) return false;
        out = s.Get<FVector2D>(L"ReturnValue");
        return true;
    };
    if (!size(sizeFn, in.gAbs) || !size(localFn, in.gLocal)) return false;
    if (!abs.SetRaw(L"Geometry", blob.data(), bytes)) return false;
    abs.Set<FVector2D>(L"LocalCoordinate", FVector2D{0.f, 0.f});
    if (!ue_wrap::Call(sCdo, abs)) return false;
    in.gTl = abs.Get<FVector2D>(L"ReturnValue");
    return true;
}

// SlateBlueprintLibrary.AbsoluteToViewport(WorldContextObject, AbsoluteDesktopCoordinate, PixelPosition&, ViewportPosition&);
// the parameter names are looked up, not assumed, and the answer is logged with them.
bool ResolveAbsoluteToViewport() {
    g_a2vFn = LibFn(L"SlateBlueprintLibrary", L"AbsoluteToViewport", &g_slateCdo);
    if (!g_a2vFn) return false;
    ParamFrame f(g_a2vFn);
    g_a2vIn = FirstParam(f, L"AbsoluteDesktopCoordinate", L"AbsoluteCoordinate");
    g_a2vPixel = FirstParam(f, L"PixelPosition", L"OutPixelPosition");
    g_a2vView = FirstParam(f, L"ViewportPosition", L"OutViewportPosition");
    return g_a2vIn && g_a2vPixel && g_a2vView && f.ParamOffset(L"WorldContextObject") >= 0;
}

bool IsHovered(void* w) {
    void* f = R::FindDispatchFunction(R::ClassOf(w), L"IsHovered", nullptr);
    if (!f) return false;
    ParamFrame fr(f);
    return ue_wrap::Call(w, fr) && fr.Get<bool>(L"ReturnValue");
}

void* TopAncestor(void* w) {
    for (int depth = 0; w && depth < 32; ++depth) {
        void* f = R::FindDispatchFunction(R::ClassOf(w), L"GetParent", nullptr);
        if (!f) return w;
        ParamFrame fr(f);
        void* parent = ue_wrap::Call(w, fr) ? fr.Get<void*>(L"ReturnValue") : nullptr;
        if (!parent) return w;
        w = parent;
    }
    return w;
}

std::string V2(bool ok, const FVector2D& v) {
    if (!ok) return "unread";
    char b[64];
    std::snprintf(b, sizeof(b), "(%.2f,%.2f)", v.X, v.Y);
    return b;
}

// The mapping's inputs and the current mapping's own samples, once, when the button has laid out.
void LogInputs() {
    char line[768];
    std::snprintf(line, sizeof(line),
                  "[native_click_probe] aim inputs: client=%ldx%ld clientOriginOnDesktop=(%ld,%ld) viewportSize=%s "
                  "viewportScale=%s viewportWidget%s abs=%s size=%s local=%s AbsoluteToViewport=%s(in=%ls pixel=%ls view=%ls)",
                  g_in.cw, g_in.ch, g_in.ox, g_in.oy, V2(g_in.vp, g_in.vpSize).c_str(),
                  g_in.scale ? std::to_string(g_in.uiScale).c_str() : "unread", g_in.geomIsRoot ? "(STAND-IN: menu root)" : "",
                  V2(g_in.geom, g_in.gTl).c_str(), V2(g_in.geom, g_in.gAbs).c_str(), V2(g_in.geom, g_in.gLocal).c_str(),
                  g_in.toViewport ? "yes" : "NO", g_a2vIn ? g_a2vIn : L"-", g_a2vPixel ? g_a2vPixel : L"-",
                  g_a2vView ? g_a2vView : L"-");
    UE_LOGW("%s", line);
    // The current mapping at the client's corners and middle: what ScreenToWidgetAbsolute answers for a known client pixel.
    // It is the identity when the answer minus the client origin is the client pixel itself.
    const long pts[3][2] = {{0, 0}, {g_in.cw / 2, g_in.ch / 2}, {g_in.cw, g_in.ch}};
    std::string cur;
    g_identity = g_in.client;
    for (const auto& p : pts) {
        FVector2D out{};
        const bool ok = U::CursorToWidgetAbsolute(FVector2D{static_cast<float>(p[0]), static_cast<float>(p[1])}, out);
        g_identity = g_identity && ok && std::fabs(out.X - static_cast<float>(g_in.ox + p[0])) <= kIdentityTol &&
                     std::fabs(out.Y - static_cast<float>(g_in.oy + p[1])) <= kIdentityTol;
        char b[96];
        std::snprintf(b, sizeof(b), " client(%ld,%ld)->abs%s", p[0], p[1], V2(ok, out).c_str());
        cur += b;
    }
    UE_LOGW("[native_click_probe] aim current mapping:%s identity=%s | column abs=(%.1f,%.1f) size=(%.1f,%.1f) | button "
            "natural abs=(%.1f,%.1f) size=(%.1f,%.1f) abs/local=%.4f",
            cur.c_str(), g_identity ? "yes" : "no", g_colTl.X, g_colTl.Y, g_colSz.X, g_colSz.Y, g_btnTl0.X, g_btnTl0.Y,
            g_btnSz.X, g_btnSz.Y, g_scale);
}

void ReadInputs() {
    g_in = Inputs{};
    HWND w = coop::dev::game_window::GameWindow();
    RECT cr{};
    if (w && ::GetClientRect(w, &cr)) {
        g_in.client = true;
        g_in.cw = cr.right - cr.left;
        g_in.ch = cr.bottom - cr.top;
        POINT o{0, 0};
        if (::ClientToScreen(w, &o)) { g_in.ox = o.x; g_in.oy = o.y; }
    }
    void* ctx = E::GetWorldContext();
    g_in.vp = ctx && ViewportSize(ctx, g_in.vpSize);
    g_in.scale = ctx && ViewportScale(ctx, g_in.uiScale);
    g_in.geom = ctx && ViewportGeometry(ctx, g_in);
    if (!g_in.geom) {
        // The viewport widget is not reachable by reflection: the screen's own top widget spans the viewport in a menu, and its
        // rect stands in, labelled in the log so the reading is never taken for the viewport widget's.
        void* top = TopAncestor(g_panel);
        FVector2D tl{}, sz{};
        if (top && U::WidgetScreenRect(top, tl, sz) && sz.X >= 1.f && sz.Y >= 1.f) {
            g_in.geom = g_in.geomIsRoot = true;
            g_in.gTl = tl;
            g_in.gAbs = sz;
        }
    }
    g_in.toViewport = ResolveAbsoluteToViewport();
}

// The one click's outcome, logged with where it was posted and what the pointer read back there.
void Finish(const char* note) {
    long hx = 0, hy = 0;
    const bool rb = NS::CursorInWidgetSpace(hx, hy);
    UE_LOGW("[native_click_probe] aim done: identity=%s clicked=%d | client=(%ld,%ld) readback=%s hov=%d%s%s",
            g_identity ? "yes" : "no", g_clicked ? 1 : 0, g_aim.x, g_aim.y,
            rb ? (std::to_string(hx) + "," + std::to_string(hy)).c_str() : "unread", g_hov ? 1 : 0, *note ? " " : "", note);
    g_ph = Ph::Done;
}

}  // namespace

bool Begin(void* panel, const char** why) {
    g_ph = Ph::Idle;
    g_waited = g_clicks = g_hovers = 0;
    g_identity = g_hov = g_clicked = false;
    g_why = "";
    void* boxCls = R::FindClass(L"SizeBox");
    void* btnCls = R::FindClass(L"Button");
    g_box = boxCls ? E::SpawnUObject(boxCls, panel) : nullptr;
    g_btn = btnCls ? E::SpawnUObject(btnCls, panel) : nullptr;
    if (!g_box || !g_btn) { *why = "the size box or the button would not spawn"; return false; }
    U::SetSizeBoxWidth(g_box, kBtnUnits);
    U::SetSizeBoxHeight(g_box, kBtnUnits);
    if (!U::SetContent(g_box, g_btn)) { *why = "the button would not go into its size box"; return false; }
    void* slot = U::AddChild(panel, g_box);
    if (!slot) { *why = "the size box would not attach to the panel"; return false; }
    g_panel = panel;
    // Left and Top: a Fill slot would stretch the box across the column.
    U::SetSlotAlign(slot, P::off::UVerticalBoxSlot_HAlign, P::off::UVerticalBoxSlot_VAlign, 1, 1);
    E::SetWidgetVisibility(g_btn, 0);   // ESlateVisibility::Visible -- hit-testable
    if (!WC::BindDelegate(g_btn, L"OnClicked", &OnClicked) || !WC::BindDelegate(g_btn, L"OnHovered", &OnHovered)) {
        *why = "a delegate was not bound by widget_click";
        return false;
    }
    if (!ui::native_pointer::Held()) {
        coop::dev::drill_cursor::EnsureInstalled();   // the row decides; Slate's hover then follows the held point
        ui::native_pointer::Hold();
    }
    g_ph = Ph::Layout;
    return true;
}

Result Tick(void* panel) {
    if (g_ph == Ph::Idle) return Result::Invalid;
    if (g_ph == Ph::Done) return Result::Done;
    if (panel != g_panel) return Result::Abandoned;
    const auto invalid = [](const char* why) { g_why = why; return Result::Invalid; };

    switch (g_ph) {
        case Ph::Layout: {
            FVector2D tl{}, sz{}, ctl{}, csz{};
            float scale = 0.f;
            if (U::WidgetScreenRect(g_btn, tl, sz, &scale) && sz.X >= 1.f && sz.Y >= 1.f && scale > 0.f &&
                U::WidgetScreenRect(g_panel, ctl, csz) && csz.X >= 1.f && csz.Y >= 1.f) {
                g_btnTl0 = tl;
                g_btnSz = sz;
                g_scale = scale;
                g_colTl = ctl;
                g_colSz = csz;
                ReadInputs();
                LogInputs();
                g_waited = 0;
                PC::Forget(g_aim);
                g_ph = Ph::Aim;
                return Result::Running;
            }
            if (++g_waited >= kLayoutBound) return invalid("the button never laid out");
            return Result::Running;
        }

        case Ph::Aim:
            switch (PC::AimAtWidget(g_aim, g_btn)) {
                case PC::Aimed::NoWindow: return invalid("the game window was not found to post to");
                case PC::Aimed::Wait:
                    if (++g_waited >= kAimBound) return invalid("the aim never reached the button");
                    return Result::Running;
                case PC::Aimed::On:
                    g_hoversBefore = g_hovers;
                    g_waited = 0;
                    g_ph = Ph::Hover;
                    return Result::Running;
            }
            return Result::Running;

        case Ph::Hover:
            if (++g_waited < kHoverTicks) return Result::Running;
            g_hov = g_hovers > g_hoversBefore || IsHovered(g_btn);
            if (!g_hov) {
                // A point Slate did not hover on is not pressed: whatever sits under it would take the click.
                Finish("no hover: not pressed");
                return Result::Running;
            }
            g_clicksBefore = g_clicks;
            switch (PC::PostDown(g_aim, g_btn)) {
                case PC::Pressed::Sent:     break;
                case PC::Pressed::Moved:    g_waited = 0; g_ph = Ph::Aim; return Result::Running;
                case PC::Pressed::NoWindow: return invalid("the game window was not found to post to");
            }
            g_ph = Ph::Up;
            return Result::Running;

        case Ph::Up:
            if (!PC::PostUp(g_aim)) return invalid("the game window was not found to post to");
            g_waited = 0;
            g_ph = Ph::Handled;
            return Result::Running;

        case Ph::Handled: {
            const bool seen = g_clicks > g_clicksBefore;
            // The effect is judged first, and the click asked about only while it is missing, as posted_click documents.
            if (seen || PC::ClickHandled(g_aim) || ++g_waited >= kHandledBound) {
                g_clicked = seen;
                Finish(!seen && g_waited >= kHandledBound ? "the release was never handled" : "");
            }
            return Result::Running;
        }

        case Ph::Idle:
        case Ph::Done:
            return Result::Done;
    }
    return Result::Running;
}

const char* Why() { return g_why; }

void End() {
    if (g_btn) WC::Unbind(g_btn);
    if (g_box && g_panel) U::RemoveChild(g_panel, g_box);
    g_btn = g_box = g_panel = nullptr;
}

void Forget() {
    if (g_btn) WC::Unbind(g_btn);
    g_btn = g_box = g_panel = nullptr;
}

void Summary(char* out, size_t size) {
    if (g_ph != Ph::Done) {
        std::snprintf(out, size, "INVALID");
        return;
    }
    std::snprintf(out, size, "identity=%s, clicked=%d", g_identity ? "yes" : "no", g_clicked ? 1 : 0);
}

}  // namespace coop::dev::native_click_probe_aim
