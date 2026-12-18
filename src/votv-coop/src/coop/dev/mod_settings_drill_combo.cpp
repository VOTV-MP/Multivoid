// coop/dev/mod_settings_drill_combo.cpp -- the mod-settings drill's combo leg: the combo's row scrolled to the top of the view, the
// wait for its list to open, and the press on the list's row. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::mod_settings_drill::detail::combo {
namespace {

namespace R     = ue_wrap::reflection;
namespace U     = ue_wrap::umg;
namespace MS    = ui::mod_settings;
namespace CR    = coop::config_registry;
namespace calls = ui::mod_settings::calls;

// How long the open list is held still for its picture.
constexpr uint64_t kOpenHoldMs = 3000;

bool  g_popup = false;                // the list is open and the press is on its row
int   g_row = 1;                      // the list's row the press is on, counted from 1
bool  g_pressSaid = false;            // the row height and the press point were said
float g_top = 0.f;                    // the combo's top on the last tick of its scroll; said once it holds still at the top
bool  g_said = false;
char  g_pressNote[112] = "";          // where the press on the list was aimed, and the combo's rect it was aimed from
char  g_why[160] = "";
uint64_t g_holdUntil = 0;             // the open list's picture hold ends at this tick; 0 before it began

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

// The address of `member` inside the struct at `base`, whose type is `type`; null when the type has no such member.
const uint8_t* MemberAt(void* type, const uint8_t* base, const wchar_t* member) {
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(type))
        if (f.name == member) return base + f.offset;
    return nullptr;
}

// `n` floats at `p`, as "(a,b,..)", or "unreflected" for a null pointer. FVector2D and FMargin are plain runs of floats.
std::string Floats(const uint8_t* p, int n) {
    if (!p) return "unreflected";
    std::string out = "(";
    for (int i = 0; i < n; ++i) {
        float v = 0.f;
        std::memcpy(&v, p + i * sizeof(float), sizeof(v));
        char buf[24];
        std::snprintf(buf, sizeof(buf), "%s%.1f", i ? "," : "", double(v));
        out += buf;
    }
    return out + ")";
}

// The combo's content padding above and below its text (an FMargin is the floats Left, Top, Right, Bottom); false when the class
// does not reflect it.
bool PaddingTopBottom(void* w, float& top, float& bottom) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(w), L"ContentPadding");
    if (off < 0) return false;
    const uint8_t* p = static_cast<const uint8_t*>(w) + off;
    std::memcpy(&top, p + sizeof(float), sizeof(float));
    std::memcpy(&bottom, p + 3 * sizeof(float), sizeof(float));
    return true;
}

// What sets the height of a row of the open list, said once so the popup's rows can be computed instead of guessed: the combo's
// font size and content padding, and the image size and margin of each brush of its item style. What the class does not reflect
// is said as such.
void SayStyle(void* w) {
    void* cls = R::ClassOf(w);
    const uint8_t* obj = static_cast<const uint8_t*>(w);
    auto at = [&](const wchar_t* prop) -> const uint8_t* {
        const int32_t off = R::FindPropertyOffset(cls, prop);
        return off >= 0 ? obj + off : nullptr;
    };
    const uint8_t* font = at(L"Font");
    const uint8_t* size = font ? MemberAt(R::PropertyInnerStruct(cls, L"Font"), font, L"Size") : nullptr;
    int32_t fontSize = 0;
    if (size) std::memcpy(&fontSize, size, sizeof(fontSize));
    void* itemType = R::PropertyInnerStruct(cls, L"ItemStyle");
    const uint8_t* item = at(L"ItemStyle");
    const std::string fontText = size ? std::to_string(fontSize) : "unreflected";
    UE_LOGI("%s: combo style: Font.Size=%s, ContentPadding(L,T,R,B)=%s, ItemStyle %s", kTag, fontText.c_str(),
            Floats(at(L"ContentPadding"), 4).c_str(), item && itemType ? "reflected" : "unreflected");
    if (!item || !itemType) return;
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(itemType)) {
        void* brush = R::PropertyInnerStruct(itemType, f.name.c_str());
        if (!brush) continue;
        const uint8_t* base = item + f.offset;
        const uint8_t* imageSize = MemberAt(brush, base, L"ImageSize");
        const uint8_t* margin = MemberAt(brush, base, L"Margin");
        if (!imageSize && !margin) continue;
        UE_LOGI("%s: combo style: ItemStyle.%s ImageSize=%s Margin(L,T,R,B)=%s", kTag, calls::Narrow(f.name).c_str(),
                Floats(imageSize, 2).c_str(), Floats(margin, 4).c_str());
    }
}

// The list's open state; false when it cannot be read, with the reason in g_why.
bool ReadOpen(bool& open) {
    if (calls::GetBool(Widget(), L"ComboBoxString", L"IsOpen", open)) return true;
    std::snprintf(g_why, sizeof(g_why), "the combo's open state could not be read");
    return false;
}

}  // namespace

bool PopupOpen() { return g_popup; }

void Begin(const std::string& was) { g_row = was == "all" ? 2 : 1; }

void End() {
    g_popup = false;
    g_pressSaid = false;
}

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
    // The frame is held still before the press, for the runner's picture of the open list, as a section is for its own. The hold
    // decides no verdict.
    if (g_holdUntil == 0) {
        SayStyle(Widget());
        UE_LOGI("rig: SHOT combo-open");
        g_holdUntil = ::GetTickCount64() + kOpenHoldMs;
    }
    if (::GetTickCount64() < g_holdUntil) return Pace::Wait;
    g_holdUntil = 0;
    UE_LOGI("%s: the combo's list is open; pressing its row %d", kTag, g_row);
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
// geometry. A row is the combo's text line: the combo's local height less its content padding, in pixels by the combo's own scale
// (absolute height over local height); row k's centre is k - 0.5 rows below the combo's bottom.
bool PressPoint(const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz, float& x, float& y, const char*& why) {
    float top = 0.f, bottom = 0.f;
    ue_wrap::FVector2D local{};
    if (!PaddingTopBottom(Widget(), top, bottom)) {
        why = "the combo's ContentPadding is not reflected, so a row's height cannot be computed";
        return false;
    }
    if (!U::WidgetLocalSize(Widget(), local) || local.Y < 1.f) {
        why = "the combo's local height could not be read, so a row's height cannot be computed";
        return false;
    }
    const float rowH = (local.Y - top - bottom) * (sz.Y / local.Y);
    if (rowH < 1.f) {
        why = "the row height computed from the combo's geometry is under a pixel";
        return false;
    }
    x = tl.X + sz.X * 0.5f;
    y = tl.Y + sz.Y + (static_cast<float>(g_row) - 0.5f) * rowH;
    std::snprintf(g_pressNote, sizeof(g_pressNote), "pressed (%.1f,%.1f) = row %d, row height %.1f, combo rect (%.0f,%.0f) %.0fx%.0f",
                  double(x), double(y), g_row, double(rowH), double(tl.X), double(tl.Y), double(sz.X), double(sz.Y));
    if (!g_pressSaid) {
        g_pressSaid = true;
        UE_LOGI("%s: combo local height %.1f, padding top %.1f bottom %.1f; %s", kTag, double(local.Y), double(top), double(bottom),
                g_pressNote);
    }
    return true;
}

}  // namespace coop::dev::mod_settings_drill::detail::combo
