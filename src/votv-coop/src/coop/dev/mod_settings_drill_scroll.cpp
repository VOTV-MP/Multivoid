// coop/dev/mod_settings_drill_scroll.cpp -- the mod-settings drill's scroll of a row to the top of the settings view, shared by every
// leg that presses a row. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "ui/mod_settings/mod_settings.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <cmath>
#include <cstdio>

namespace coop::dev::mod_settings_drill::detail::scroll {
namespace {

namespace U  = ue_wrap::umg;
namespace MS = ui::mod_settings;

float g_top = 0.f;        // the row's top on the last tick of its scroll
bool  g_said = false;     // the rect after the scroll was said
char  g_why[160] = "";

// The row's rect and the scroll box's, said with when they were read (a row not yet painted reads a zero rect).
void SayRect(const char* when, const char* what, void* w) {
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    U::WidgetScreenRect(w, tl, sz);
    U::WidgetScreenRect(MS::Scroll(), stl, ssz);
    UE_LOGI("%s: %s row %s: rect (%.0f,%.0f) %.0fx%.0f, scroll box (%.0f,%.0f) %.0fx%.0f", kTag, what, when, double(tl.X), double(tl.Y),
            double(sz.X), double(sz.Y), double(stl.X), double(stl.Y), double(ssz.X), double(ssz.Y));
}

// Whether the box has nothing further to scroll: its distance from the top, as a share of the content, is the whole travel. A row
// near the end of the content cannot reach the top of the view, and this is where it stops.
bool AtEnd() {
    void* box = MS::Scroll();
    float fraction = 0.f, end = 0.f;
    ue_wrap::FVector2D local{};
    if (!U::ViewOffsetFraction(box, fraction) || !U::ScrollOffsetOfEnd(box, end) || !U::WidgetLocalSize(box, local)) return false;
    return fraction * (end + local.Y) >= end - 1.f;
}

// The row has been moved as far as the box takes it: in the view, its top at the box's top or the box at its end, and the same top
// on two ticks running, so the scroll the box held back has been done and not merely not started.
bool Settled(void* w, const char* what) {
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    if (!Rect(w, tl, sz) || !Rect(MS::Scroll(), stl, ssz)) return false;
    const float below = tl.Y - stl.Y;
    const bool still = std::fabs(tl.Y - g_top) < 0.5f;
    g_top = tl.Y;
    const bool settled = still && ((below >= -1.f && below <= sz.Y) || AtEnd());
    if (settled && !g_said) {
        g_said = true;
        SayRect("after the scroll", what, w);
    }
    return settled;
}

}  // namespace

// The request is held by the scroll box until it can be honoured, so it is made once and the view is read after.
Pace ToTop(void* w, bool& requested, const char* what, const char*& why) {
    if (!requested) {
        SayRect("before the scroll", what, w);
        g_top = -1e9f;
        g_said = false;
        requested = U::ScrollWidgetIntoView(MS::Scroll(), w, false, U::ScrollWhere::TopOrLeft);
        if (!requested) {
            std::snprintf(g_why, sizeof(g_why), "the scroll box did not take the request to show the %s row", what);
            why = g_why;
            return Pace::Invalid;
        }
        return Pace::Wait;
    }
    if (!InView(MS::Scroll(), w)) return Pace::Wait;
    return Settled(w, what) ? Pace::Done : Pace::Wait;
}

}  // namespace coop::dev::mod_settings_drill::detail::scroll
