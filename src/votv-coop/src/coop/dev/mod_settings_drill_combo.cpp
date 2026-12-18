// coop/dev/mod_settings_drill_combo.cpp -- the mod-settings drill's combo leg: the combo's row scrolled to the top of the view, the
// wait for its list to open, and the press on the list's row. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <cmath>
#include <cstdio>
#include <string>

namespace coop::dev::mod_settings_drill::detail::combo {
namespace {

namespace U     = ue_wrap::umg;
namespace MS    = ui::mod_settings;
namespace CR    = coop::config_registry;
namespace calls = ui::mod_settings::calls;

// Where the list's press lands: in combo heights below the combo's top, which is the middle of a row when a row is as tall as the
// combo (the first row at 1.5, the second at 2.5).
constexpr float kPopupFirst = 1.5f, kPopupSecond = 2.5f;

bool  g_popup = false;                // the list is open and the press is on its row
float g_drop = kPopupSecond;
float g_top = 0.f;                    // the combo's top on the last tick of its scroll; said once it holds still at the top
bool  g_said = false;
char  g_pressNote[112] = "";          // where the press on the list was aimed, and the combo's rect it was aimed from
char  g_why[160] = "";

void* Widget() { return MS::Control(CR::rows::net_ice.row); }

// The combo's rect and the scroll box's, said with when they were read (a row not yet painted reads a zero rect).
void SayRect(const char* when, void* w) {
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    U::WidgetScreenRect(w, tl, sz);
    U::WidgetScreenRect(MS::Scroll(), stl, ssz);
    UE_LOGI("%s: combo row %s: rect (%.0f,%.0f) %.0fx%.0f, scroll box (%.0f,%.0f) %.0fx%.0f", kTag, when, double(tl.X), double(tl.Y),
            double(sz.X), double(sz.Y), double(stl.X), double(stl.Y), double(ssz.X), double(ssz.Y));
}

// The combo's row is where its list has room to open below it: its top at the scroll box's top, and the same top on two ticks
// running, so the scroll the box held back has been done and not merely not started.
bool AtTop(void* w) {
    ue_wrap::FVector2D tl{}, sz{}, stl{}, ssz{};
    if (!Rect(w, tl, sz) || !Rect(MS::Scroll(), stl, ssz)) return false;
    const float below = tl.Y - stl.Y;
    const bool settled = below >= -1.f && below <= sz.Y && std::fabs(tl.Y - g_top) < 0.5f;
    g_top = tl.Y;
    if (settled && !g_said) {
        g_said = true;
        SayRect("after the scroll", w);
    }
    return settled;
}

// The list's open state; false when it cannot be read, with the reason in g_why.
bool ReadOpen(bool& open) {
    if (calls::GetBool(Widget(), L"ComboBoxString", L"IsOpen", open)) return true;
    std::snprintf(g_why, sizeof(g_why), "the combo's open state could not be read");
    return false;
}

}  // namespace

bool PopupOpen() { return g_popup; }

void Begin(const std::string& was) { g_drop = was == "all" ? kPopupSecond : kPopupFirst; }

void End() { g_popup = false; }

// The request is held by the scroll box until it can be honoured, so it is made once and the view is read after. The combo goes to
// the top of the view: Slate opens its list upward when the room below the combo is short.
Pace Scroll(void* w, bool& requested, const char*& why) {
    if (!requested) {
        SayRect("before the scroll", w);
        g_top = -1e9f;
        g_said = false;
        requested = U::ScrollWidgetIntoView(MS::Scroll(), w, false, U::ScrollWhere::TopOrLeft);
        if (!requested) {
            why = "the scroll box did not take the request to show the combo row";
            return Pace::Invalid;
        }
        return Pace::Wait;
    }
    if (!InView(MS::Scroll(), w)) return Pace::Wait;
    return AtTop(w) ? Pace::Done : Pace::Wait;
}

Pace WaitOpen(const char*& why) {
    bool open = false;
    if (!ReadOpen(open)) {
        why = g_why;
        return Pace::Invalid;
    }
    if (!open) return Pace::Wait;
    UE_LOGI("%s: the combo's list is open; pressing its %s row", kTag, g_drop == kPopupFirst ? "first" : "second");
    g_popup = true;
    return Pace::Done;
}

// The press closed the list and chose nothing: it landed outside every row, a cause of the aim and so INVALID.
Pace WaitPopup(const char*& why) {
    bool open = true;
    if (!ReadOpen(open)) {
        why = g_why;
        return Pace::Invalid;
    }
    if (open) return Pace::Wait;
    std::snprintf(g_why, sizeof(g_why), "the press on the combo's list chose no option and the list closed: %s", g_pressNote);
    why = g_why;
    return Pace::Invalid;
}

// The open list is a Slate menu under the combo; its rows are no widgets of ours, so the press is aimed by the combo's own
// geometry: its height stands for a row's.
void PressPoint(const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz, float& x, float& y) {
    x = tl.X + sz.X * 0.5f;
    y = tl.Y + sz.Y * g_drop;
    std::snprintf(g_pressNote, sizeof(g_pressNote), "pressed (%.0f,%.0f), combo rect (%.0f,%.0f) %.0fx%.0f", double(x), double(y),
                  double(tl.X), double(tl.Y), double(sz.X), double(sz.Y));
}

}  // namespace coop::dev::mod_settings_drill::detail::combo
