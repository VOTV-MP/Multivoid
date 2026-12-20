// coop/dev/mod_settings_drill_scroll.cpp -- the mod-settings drill's scroll of a row to the top of the settings view, shared by every
// leg that presses a row. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace coop::dev::mod_settings_drill::detail::scroll {
namespace {

namespace U  = ue_wrap::umg;

// How long a row is given to settle after the request: the box answers within frames, so a row still moving or outside the box
// after this has not been taken.
constexpr uint64_t kSettleMs = 3000;

float    g_top = 0.f;       // the row's top on the last tick of its scroll
bool     g_said = false;    // the rect after the scroll was said
uint64_t g_since = 0;       // the tick the request was made at
char     g_why[256] = "";

// The row's rect and the scroll box's, said with when they were read (a row not yet painted reads a zero rect).
void SayRect(void* scroll, const char* when, const char* what, void* w) {
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    U::WidgetScreenRect(w, tl, sz);
    U::WidgetScreenRect(scroll, stl, ssz);
    UE_LOGI("%s: %s row %s: rect (%.0f,%.0f) %.0fx%.0f, scroll box (%.0f,%.0f) %.0fx%.0f", kTag, what, when, double(tl.X), double(tl.Y),
            double(sz.X), double(sz.Y), double(stl.X), double(stl.Y), double(ssz.X), double(ssz.Y));
}

// The row has been moved where the box puts it: its whole rect lies inside the scroll box's, and its top is the same on two ticks
// running, so the scroll the box held back has been done and not merely not started.
bool Settled(void* scroll, void* w, const char* what) {
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    if (!Rect(w, tl, sz) || !Rect(scroll, stl, ssz)) return false;
    const bool still = std::fabs(tl.Y - g_top) < 0.5f;
    g_top = tl.Y;
    const bool inside = tl.X >= stl.X - 1.f && tl.Y >= stl.Y - 1.f && tl.X + sz.X <= stl.X + ssz.X + 1.f &&
                        tl.Y + sz.Y <= stl.Y + ssz.Y + 1.f;
    if (!still || !inside) return false;
    if (!g_said) {
        g_said = true;
        SayRect(scroll, "settled", what, w);
    }
    return true;
}

}  // namespace

// The widget is scrolled to `where` in the view and read as settled. The request is held by the scroll box until it can be
// honoured, so it is made once and the view is read after.
Pace ToView(void* scroll, void* w, bool& requested, const char* what, const char*& why, U::ScrollWhere where) {
    if (!requested) {
        SayRect(scroll, "before the scroll", what, w);
        g_top = -1e9f;
        g_said = false;
        g_since = ::GetTickCount64();
        requested = U::ScrollWidgetIntoView(scroll, w, false, where);
        if (!requested) {
            std::snprintf(g_why, sizeof(g_why), "the scroll box did not take the request to show the %s row", what);
            why = g_why;
            return Pace::Invalid;
        }
        return Pace::Wait;
    }
    if (Settled(scroll, w, what)) return Pace::Done;
    if (::GetTickCount64() - g_since <= kSettleMs) return Pace::Wait;
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    U::WidgetScreenRect(w, tl, sz);
    U::WidgetScreenRect(scroll, stl, ssz);
    std::snprintf(g_why, sizeof(g_why),
                  "the %s row did not settle inside the scroll box within %llu ms: row rect (%.0f,%.0f) %.0fx%.0f, box rect (%.0f,%.0f) "
                  "%.0fx%.0f",
                  what, static_cast<unsigned long long>(kSettleMs), double(tl.X), double(tl.Y), double(sz.X), double(sz.Y), double(stl.X),
                  double(stl.Y), double(ssz.X), double(ssz.Y));
    why = g_why;
    return Pace::Invalid;
}

Pace ToTop(void* scroll, void* w, bool& requested, const char* what, const char*& why) {
    return ToView(scroll, w, requested, what, why, U::ScrollWhere::TopOrLeft);
}

}  // namespace coop::dev::mod_settings_drill::detail::scroll
