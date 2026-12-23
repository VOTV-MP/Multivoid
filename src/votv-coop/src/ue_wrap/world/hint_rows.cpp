// ue_wrap/world/hint_rows.cpp -- see header.

#include "ue_wrap/world/hint_rows.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstring>

namespace ue_wrap::hint_rows {
namespace {

namespace R = ue_wrap::reflection;
namespace U = ue_wrap::umg;

bool g_layOutOff = false;   // game thread; set once at boot

void* ObjectAt(void* obj, R::InstanceOffset& off) {
    const int32_t at = obj ? off.Of(obj) : -1;
    return at < 0 ? nullptr : *reinterpret_cast<void**>(static_cast<uint8_t*>(obj) + at);
}

// URetainerBox::SetRetainRendering: whether the box draws its content into a texture of its own.
bool SetRetained(void* retainer, bool on) {
    void* const fn = R::FindFunction(R::ClassOf(retainer), L"SetRetainRendering");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && f.Set<bool>(L"bInRetainRendering", on) && ue_wrap::Call(retainer, f);
}

}  // namespace

void* Panel() {
    static CachedObjRef s_gamemode, s_panel;
    static R::InstanceOffset sHints{L"hints"}, sBox{L"verT_hinTs"};
    void* const gamemode = world_singleton::Gamemode();
    if (!gamemode) return nullptr;
    if (s_gamemode.Is(gamemode)) {
        if (void* const panel = s_panel.Get()) return panel;
    }
    s_gamemode.Set(gamemode);
    s_panel.Set(ObjectAt(ObjectAt(gamemode, sHints), sBox));
    return s_panel.Get();
}

bool IsRow(void* widget) {
    return widget && R::NameEquals(R::NameOf(R::ClassOf(widget)), L"ui_hint_C");
}

void* LastRow() {
    void* const panel = Panel();
    const int32_t count = panel ? U::ChildCount(panel) : 0;
    void* const row = count > 0 ? U::ChildAt(panel, count - 1) : nullptr;
    return IsRow(row) ? row : nullptr;
}

Parts PartsOf(void* row) {
    static R::InstanceOffset sRetainer{L"RetainerBox_80"}, sText{L"Tex_infoTex"}, sCanvas{L"canv"};
    return Parts{ObjectAt(row, sRetainer), ObjectAt(row, sText), ObjectAt(row, sCanvas)};
}

bool Pos(void* row, float& out) {
    static R::InstanceOffset sPos{L"pos"};
    const int32_t at = row ? sPos.Of(row) : -1;
    if (at < 0) return false;
    std::memcpy(&out, static_cast<uint8_t*>(row) + at, sizeof(out));
    return true;
}

std::wstring Text(void* row) {
    void* const block = row ? PartsOf(row).text : nullptr;
    void* const fn = block ? R::FindFunction(R::ClassOf(block), L"GetText") : nullptr;
    if (!fn) return {};
    ue_wrap::ParamFrame f(fn);
    uint8_t text[ue_wrap::ftext_utils::kFTextSize] = {};
    if (!f.valid() || !ue_wrap::Call(block, f) || !f.GetRaw(L"ReturnValue", text, static_cast<int32_t>(sizeof(text))))
        return {};
    return ue_wrap::ftext_utils::FTextToString(text);
}

bool LayOut(void* row) {
    void* const panel = Panel();
    void* const retainer = PartsOf(row).retainer;
    if (!panel || !retainer) return false;
    // The pass starts at the panel, which is on screen and so passes the window's own layout scale down; a pass started
    // at the new row would run at scale 1, where the text's pixel size differs. A retainer that renders on its own hides
    // its content from a pass from above, so it is an ordinary container for the length of this one.
    const bool opened = SetRetained(retainer, false);
    U::ForceLayoutPrepass(panel);
    if (opened) SetRetained(retainer, true);
    ue_wrap::FVector2D size{};
    return opened && U::WidgetDesiredSize(retainer, size) && size.X > 0.f;
}

void SetLayOutOff(bool off) { g_layOutOff = off; }

bool LayOutOff() { return g_layOutOff; }

}  // namespace ue_wrap::hint_rows
