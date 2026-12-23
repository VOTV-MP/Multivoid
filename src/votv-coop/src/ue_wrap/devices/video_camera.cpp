// ue_wrap/devices/video_camera.cpp -- see ue_wrap/devices/video_camera.h.

#include "ue_wrap/devices/video_camera.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>

namespace ue_wrap::video_camera {
namespace {

namespace R = reflection;

// UWidget::Visibility as ESlateVisibility: the manager's updUI writes 4 (SelfHitTestInvisible) to show the
// overlay and 1 (Collapsed) to hide it.
constexpr uint8_t kCollapsed = 1;
constexpr uint8_t kHidden = 2;

// A property's offset on a class, looked up again when the class is a new object (a new world's).
struct Field {
    const wchar_t* name;
    void* cls = nullptr;
    int32_t off = -1;
    int32_t On(void* c) {
        if (c != cls) { cls = c; off = c ? R::FindPropertyOffset(c, name) : -1; }
        return off;
    }
};

Field g_manager{L"RCM_manager"};
Field g_camUI{L"camUI"};
Field g_visibility{L"Visibility"};
Field g_time{L"time"};
Field g_canvas{L"canvas_settings"};
Field g_canvasVisibility{L"Visibility"};
Field g_switcher{L"switcher_settings"};
Field g_page{L"ActiveWidgetIndex"};
Field g_controlsTab{L"button_tab_controls"};
Field g_record{L"button_controls_recording"};

constexpr int32_t kControlsPage = 3;  // the switcher's page that button_tab_controls turns to

void* ReadObj(void* obj, Field& f) {
    const int32_t off = obj ? f.On(R::ClassOf(obj)) : -1;
    return off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(obj) + off) : nullptr;
}

}  // namespace

bool ReadView(View& out) {
    out = View::None;
    void* manager = ReadObj(world_singleton::Gamemode(), g_manager);
    if (!manager || !R::IsLive(manager)) return false;
    void* ui = ReadObj(manager, g_camUI);
    const int32_t visOff = ui && R::IsLive(ui) ? g_visibility.On(R::ClassOf(ui)) : -1;
    if (visOff < 0) return false;
    const uint8_t vis = *(static_cast<const uint8_t*>(ui) + visOff);
    if (vis == kCollapsed || vis == kHidden) return true;
    // The native recorder's own answer (BaseRecord::GetIsRecording), true while a recording is paused too.
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(manager), L"GetIsRecording");
    ParamFrame pf(fn);
    if (!fn || !pf.valid() || !Call(manager, pf)) return false;
    out = pf.Get<bool>(L"ReturnValue") ? View::Recording : View::Viewfinder;
    return true;
}

bool ReadTakeSeconds(float& out) {
    void* manager = ReadObj(world_singleton::Gamemode(), g_manager);
    if (!manager || !R::IsLive(manager)) return false;
    const int32_t off = g_time.On(R::ClassOf(manager));
    if (off < 0) return false;
    out = *reinterpret_cast<const float*>(static_cast<const char*>(manager) + off);
    return true;
}

bool ReadScreen(Screen& out) {
    out = Screen{};
    void* const manager = ReadObj(world_singleton::Gamemode(), g_manager);
    void* const ui = manager && R::IsLive(manager) ? ReadObj(manager, g_camUI) : nullptr;
    if (!ui || !R::IsLive(ui)) return false;
    void* const canvas = ReadObj(ui, g_canvas);
    void* const switcher = ReadObj(ui, g_switcher);
    void* const tab = ReadObj(ui, g_controlsTab);
    void* const record = ReadObj(ui, g_record);
    if (!canvas || !switcher || !tab || !record) return false;
    const int32_t visOff = g_canvasVisibility.On(R::ClassOf(canvas));
    const int32_t pageOff = g_page.On(R::ClassOf(switcher));
    if (visOff < 0 || pageOff < 0) return false;
    const uint8_t vis = *(static_cast<const uint8_t*>(canvas) + visOff);
    out.open = vis != kCollapsed && vis != kHidden;
    out.controlsUp = *reinterpret_cast<const int32_t*>(static_cast<const char*>(switcher) + pageOff) == kControlsPage;
    out.controlsTab = tab;
    out.recordButton = record;
    return true;
}

}  // namespace ue_wrap::video_camera
