// coop/dev/mod_settings_drill_combo.cpp -- the mod-settings drill's combo leg: the seed of its row, the wait for its list to open, and
// the press on the list's first row. See coop/dev/mod_settings_drill.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::mod_settings_drill::detail::combo {
namespace {

namespace R     = ue_wrap::reflection;
namespace MS    = ui::mod_settings;
namespace CR    = coop::config_registry;
namespace calls = ui::mod_settings::calls;

// How long the open list is held still for its picture.
constexpr uint64_t kOpenHoldMs = 3000;

// The combo row's value for the leg: its second option, so that the list's first row is always a change. How far below the combo's
// bottom the press lands: inside the first row, whose top is the combo's bottom.
constexpr const char* kSeed = "relay";
constexpr float kBelowComboPx = 4.f;

bool  g_popup = false;                // the list is open and the press is on its row
bool  g_pressSaid = false;            // the press point was said
char  g_pressNote[112] = "";          // where the press on the list was aimed, and the combo's rect it was aimed from
char  g_why[160] = "";
uint64_t g_holdUntil = 0;             // the open list's picture hold ends at this tick; 0 before it began

const CR::Row* g_row = nullptr;   // the combo row a leg named with Use; null is the connection choice

void* Widget() { return MS::Control(g_row ? g_row : CR::rows::net_ice.row); }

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

void Use(const CR::Row* row) { g_row = row; }

// The row is written through its own writer and the widgets are filled from the config, as Restore does for the drill's end. A
// fill drops what is staged, so this runs before the first leg stages anything.
void Seed() {
    MS::Restore({{CR::rows::net_ice.row, kSeed}});
    UE_LOGI("%s: the combo row %s was seeded to '%s' (its second option); the list's first row is the change", kTag,
            CR::rows::net_ice.row->key, kSeed);
}

void End() {
    g_popup = false;
    g_pressSaid = false;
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
    UE_LOGI("%s: the combo's list is open; pressing its first row", kTag);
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

// The open list is a Slate menu under the combo; its rows are no widgets of ours, and a row's height is the item font's, not the
// combo's, so the press goes where no height is needed: just under the combo, on the first row, at the combo's horizontal centre.
void PressPoint(const ue_wrap::FVector2D& tl, const ue_wrap::FVector2D& sz, float& x, float& y) {
    x = tl.X + sz.X * 0.5f;
    y = tl.Y + sz.Y + kBelowComboPx;
    std::snprintf(g_pressNote, sizeof(g_pressNote), "pressed (%.1f,%.1f), combo rect (%.0f,%.0f) %.0fx%.0f", double(x), double(y),
                  double(tl.X), double(tl.Y), double(sz.X), double(sz.Y));
    if (!g_pressSaid) {
        g_pressSaid = true;
        UE_LOGI("%s: the press on the list's first row: %s", kTag, g_pressNote);
    }
}

}  // namespace coop::dev::mod_settings_drill::detail::combo
