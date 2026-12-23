// coop/dev/object_labels_drill.cpp -- see coop/dev/object_labels_drill.h.

#include "coop/dev/object_labels_drill.h"

#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/presented_frame.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/dev/object_overlay.h"
#include "coop/input/input_owner.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_ready.h"
#include "coop/session/rig_verdict.h"
#include "harness/screenshot.h"
#include "ui/host_tools/host_tools_developer.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_tabs.h"
#include "ui/object_labels.h"
#include "ui/pause_menu_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/input_mode.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace coop::dev::object_labels_drill {
namespace {

namespace CF = coop::config;
namespace CR = ::coop::config_registry;
namespace OO = coop::dev::object_overlay;
namespace OL = ui::object_labels;
namespace W  = ui::host_tools::window;
namespace Hands = coop::dev::host_tools_drill::input;
namespace FG = coop::dev::frame_gaps;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace IM = ue_wrap::input_mode;
namespace U  = ue_wrap::umg;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "object_labels";
constexpr uint64_t kStepBoundMs = 60000;  // every bound is INVALID
// Presented frames between a change reaching the widgets and reading them: the frame that lays them out is presented late.
constexpr uint64_t kPaintFrames = 4;
constexpr float kPlacePx = 24.f;          // the box from its object's projection
constexpr float kCornerPx = 96.f;         // an object projected nearer the corner than this cannot tell the red from green
constexpr uint32_t kCostUpdates = 120;    // drawn snapshots the steady cost is taken over
constexpr int kTurnTicks = 240;           // one whole turn of the view, 1.5 degrees a tick
constexpr float kLookInput = 10.f;        // the look input given once the window is closed
constexpr float kLookDegrees = 0.5f;      // the yaw it has to move
constexpr uint64_t kLookFrames = 10;      // presented frames it has to move it in

enum class Step {
    Start, Stands, NetOff, NetOn, Cost, CostTurning, OpenTools, PressDeveloper, PressOff, ReadOff, PressOn, ReadOn, Look, Picture, Done
};

std::atomic<bool> g_hosting{false};
Step     g_step = Step::Start;
uint64_t g_stepMs = 0;
uint64_t g_paintFrom = 0;     // the presented frame the step's change reached the widgets at; 0 = not yet
uint32_t g_refreshBase = 0;   // the candidate rebuild standing when the step made its change
void*    g_actor = nullptr;   // the object step 1's label stood for
bool     g_cursorWas = false; // the cursor bit before the Tools window opened
int      g_turned = 0;        // the ticks of the turn done
float    g_turnYaw = 0.f;     // the yaw its last tick set
uint64_t g_turnFrom = 0;      // the presented frame the look input counts from; 0 = not given yet
ue_wrap::FRotator g_lookWas{};  // the control rotation the look input was given at
bool     g_rowsTaken = false;
bool     g_wasOn = false, g_wasNames = true, g_wasNet = true;
long     g_wasRadius = 25;

const char* Mode() {
    static const std::string s = CF::ResolveEnum(CR::rows::object_labels_drill);
    return s.c_str();
}

bool Armed() {
    static const bool s = std::strcmp(Mode(), "off") != 0;
    return s;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_paintFrom = 0;
    Hands::Forget();
}

void PutBack(const CR::FlagRow& row, bool was, bool byDefault) {
    if (was == byDefault) CF::ResetValue(row);
    else CF::SetValue(row, was ? "1" : "0");
}

void LogCost(const char* window) {
    const OL::Cost c = OL::ReadCost();
    UE_LOGI("[OBJECT-LABELS-DRILL] cost %s, radius 100 m, %d labels in the snapshot: mean %.3f ms worst %.3f ms over %u "
            "drawn snapshots", window, OO::Current().count, c.meanMs, c.worstMs, c.updates);
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[300];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    if (g_rowsTaken) {
        PutBack(CR::rows::object_overlay, g_wasOn, false);
        PutBack(CR::rows::object_overlay_names, g_wasNames, true);
        PutBack(CR::rows::object_overlay_net, g_wasNet, true);
        if (g_wasRadius == 25) CF::ResetValue(CR::rows::object_overlay_radius);
        else CF::SetValue(CR::rows::object_overlay_radius, std::to_string(g_wasRadius).c_str());
        g_rowsTaken = false;
    }
    if (W::IsOpen()) W::Close("object labels drill");
    Hands::Release();
    FG::Stop();
    Go(Step::Done);
    RV::Say(kTag, o, "%s", what);
}

// A wait that only the step's time bound ends.
void Within(const char* what) {
    if (::GetTickCount64() - g_stepMs > kStepBoundMs) Finish(RV::Outcome::Invalid, "%s within the bound", what);
}

bool Set(const CR::FlagRow& row, const char* value) {
    if (CF::SetValue(row, value) != CF::SetResult::Refused) return true;
    Finish(RV::Outcome::Invalid, "a row refused '%s'", value);
    return false;
}

// True once the step's change has reached the widgets (`reached`) and kPaintFrames frames have been presented since. A
// pause menu or a join's cover hides the labels by design, so nothing is judged under one.
bool Painted(bool reached, const char* what) {
    const bool covered = ui::pause_menu_state::IsPauseMenuOpen() || coop::input::input_owner::CoverUp();
    if (!g_paintFrom && reached && !covered) g_paintFrom = FG::Serial() + 1;
    if (g_paintFrom && !covered && FG::Serial() >= g_paintFrom + kPaintFrames) return true;
    Within(what);
    return false;
}

// The data was rebuilt after the step's change and the widgets show what it last published.
bool Rebuilt() {
    const OO::Snapshot& s = OO::Current();
    return s.on && s.refresh > g_refreshBase && OL::Look().serial == s.serial;
}

bool Shows(void* widget) {
    const auto visibility = U::WidgetVisibility(widget);
    return visibility && *visibility != 1 && *visibility != 2;  // neither Collapsed nor Hidden
}

std::wstring Words(void* textBlock) {
    std::wstring out;
    ui::mod_settings::calls::GetText(textBlock, L"TextBlock", L"GetText", out);
    return out;
}

bool StartsWith(const std::wstring& text, const std::wstring& head) { return text.rfind(head, 0) == 0; }

bool NetLine(void* textBlock) {
    const std::wstring text = Words(textBlock);
    return Shows(textBlock) && (StartsWith(text, L"eid 0x") || StartsWith(text, L"UNTRACKED"));
}

// No label box stands: FAIL when the snapshot holds a label on the screen, INVALID when nothing is in view.
void NoLabel() {
    const OO::Snapshot& s = OO::Current();
    ue_wrap::FVector2D screen{};
    int inView = 0;
    if (E::GetViewportSize(screen))
        for (int i = 0; i < s.count; ++i)
            if (s.labels[i].alpha > 0.02f && s.labels[i].x >= 0.f && s.labels[i].y >= 0.f && s.labels[i].x <= screen.X &&
                s.labels[i].y <= screen.Y)
                ++inView;
    if (inView) Finish(RV::Outcome::Fail, "%d labelled objects are in view and no label stands", inView);
    else Finish(RV::Outcome::Invalid, "nothing to label is in view (%d labels in the snapshot)", s.count);
}

// Where the object is on the screen now, in the viewport's pixels. False while it cannot be said.
bool Projected(void* actor, int32_t idx, ue_wrap::FVector2D& out) {
    void* const local = coop::players::Registry::Get().Local();
    void* const pc = local ? E::GetController(local) : nullptr;
    ue_wrap::FVector at{};
    return pc && R::IsLiveByIndex(actor, idx) && E::TryGetActorLocation(actor, at) &&
           E::ProjectWorldToScreen(pc, at, out, false);
}

void Start() {
    if (!CF::MasterEnabled()) {
        Finish(RV::Outcome::Invalid, "[dev] enabled=0 turns every dev feature off");
        return;
    }
    if (!coop::cheats::world_cheats::Developer() || !CF::ResolveFlag(CR::rows::drill_cursor)) {
        Finish(RV::Outcome::Invalid,
               "the Developer tab needs cheats on and [dev] devkeys=1, and its clicks drill_cursor=1");
        return;
    }
    if (!coop::players::Registry::Get().Local() || ui::pause_menu_state::IsPauseMenuOpen() ||
        coop::input::input_owner::CoverUp()) {
        Within("no world was in play");
        return;
    }
    g_wasOn = CF::ResolveFlag(CR::rows::object_overlay);
    g_wasNames = CF::ResolveFlag(CR::rows::object_overlay_names);
    g_wasNet = CF::ResolveFlag(CR::rows::object_overlay_net);
    g_wasRadius = CF::ResolveInt(CR::rows::object_overlay_radius);
    g_rowsTaken = true;
    g_refreshBase = OO::Current().refresh;
    FG::Start();
    OL::ResetCost();
    if (CF::SetValue(CR::rows::object_overlay_radius, "100") == CF::SetResult::Refused) {
        Finish(RV::Outcome::Invalid, "the radius row refused 100");
        return;
    }
    if (!Set(CR::rows::object_overlay_names, "1") || !Set(CR::rows::object_overlay_net, "1") ||
        !Set(CR::rows::object_overlay, "1"))
        return;
    Go(Step::Stands);
}

void Stands() {
    if (!Painted(Rebuilt(), "the labels did not come up")) return;
    const OL::View v = OL::Look();
    if (!v.shown) {
        Finish(RV::Outcome::Fail, "the overlay is on and no widget stands on the viewport");
        return;
    }
    if (!Shows(v.totals) || !StartsWith(Words(v.totals), L"obj overlay:")) {
        Finish(RV::Outcome::Fail, "the totals line does not stand: '%s'", ue_wrap::log::Text(Words(v.totals)).c_str());
        return;
    }
    if (!v.box) {
        NoLabel();
        return;
    }
    ue_wrap::FVector2D at{};
    if (!Projected(v.actor, v.actorIdx, at) || std::hypot(at.X, at.Y) < kCornerPx) {
        Within("the nearest label's object did not project clear of the screen's corner");
        return;
    }
    const std::wstring cls = R::ClassNameOf(v.actor).substr(0, 39);  // the label's own bound
    if (!Shows(v.text[0]) || !StartsWith(Words(v.text[0]), cls)) {
        Finish(RV::Outcome::Fail, "the nearest label's first line reads '%s', not its class %s",
               ue_wrap::log::Text(Words(v.text[0])).c_str(), ue_wrap::log::Text(cls).c_str());
        return;
    }
    if (!NetLine(v.text[1])) {
        Finish(RV::Outcome::Fail, "the nearest label shows no net identity line: '%s'",
               ue_wrap::log::Text(Words(v.text[1])).c_str());
        return;
    }
    ue_wrap::FVector2D corner{}, size{};
    if (!U::PixelRect(v.box, E::GetWorldContext(), corner, size) || size.X <= 0.f) {
        Within("the nearest label was not laid out");
        return;
    }
    const float away = std::hypot(corner.X - at.X, corner.Y - at.Y);
    if (away > kPlacePx) {
        Finish(RV::Outcome::Fail, "the nearest label stands %.0f px from its object (box %.0f,%.0f, object %.0f,%.0f)", away,
               corner.X, corner.Y, at.X, at.Y);
        return;
    }
    UE_LOGI("[OBJECT-LABELS-DRILL] step 1: %d labels; '%s' stands %.0f px from its object", v.labels,
            ue_wrap::log::Text(Words(v.text[0])).c_str(), away);
    g_actor = v.actor;
    g_refreshBase = OO::Current().refresh;
    if (!Set(CR::rows::object_overlay_net, "0")) return;
    Go(Step::NetOff);
}

// Step 2's label, once the step's change is on the screen; null box while that object's label does not stand.
bool SameLabel(OL::View& v) {
    if (!Painted(Rebuilt(), "the net row's change did not reach the labels")) return false;
    v = OL::Look(g_actor);
    if (!v.box) Within("the object's label stopped standing");
    return v.box != nullptr;
}

void NetOff() {
    OL::View v;
    if (!SameLabel(v)) return;
    if (Shows(v.text[1]) || !Shows(v.text[0])) {
        Finish(RV::Outcome::Fail, "with the net row off the label's lines show as name %d, net %d",
               Shows(v.text[0]) ? 1 : 0, Shows(v.text[1]) ? 1 : 0);
        return;
    }
    UE_LOGI("[OBJECT-LABELS-DRILL] step 2: net off, the second line left and the first stands");
    g_refreshBase = OO::Current().refresh;
    if (!Set(CR::rows::object_overlay_net, "1")) return;
    Go(Step::NetOn);
}

void NetOn() {
    OL::View v;
    if (!SameLabel(v)) return;
    if (!NetLine(v.text[1])) {
        Finish(RV::Outcome::Fail, "with the net row on again the second line reads '%s'",
               ue_wrap::log::Text(Words(v.text[1])).c_str());
        return;
    }
    UE_LOGI("[OBJECT-LABELS-DRILL] step 2: net on, the second line is back");
    LogCost("since switch-on (builds included)");
    OL::ResetCost();
    Go(Step::Cost);
}

// A posted click on `button`, carried over ticks; true once handled to its end.
bool Click(void* button, const char* what) {
    const char* invalid = nullptr;
    if (Hands::Press(button, what, invalid)) return true;
    if (invalid) Finish(RV::Outcome::Invalid, "%s: %s", what, invalid);
    else Within("a click in the Tools window was not made");
    return false;
}

void CostStanding() {
    if (OL::ReadCost().updates < kCostUpdates) {
        Within("the labels did not keep drawing");
        return;
    }
    LogCost("standing");
    OL::ResetCost();
    Go(Step::CostTurning);
}

// The view goes once around: objects come into it and leave it, which is what the pool costs most at.
void CostTurning() {
    void* const pc = IM::LocalPlayerController();
    if (!pc) {
        Finish(RV::Outcome::Invalid, "no local controller to turn the view with");
        return;
    }
    if (ui::pause_menu_state::IsPauseMenuOpen() || coop::input::input_owner::CoverUp()) {
        Finish(RV::Outcome::Invalid, "the world left play while the view went around");
        return;
    }
    ue_wrap::FRotator view = E::GetControlRotation(pc);
    if (g_turned < kTurnTicks) {
        if (g_turned && std::fabs(std::remainder(view.Yaw - g_turnYaw, 360.f)) > kLookDegrees) {
            Finish(RV::Outcome::Invalid, "the view did not take the turn: yaw %.1f, set %.1f", view.Yaw, g_turnYaw);
            return;
        }
        view.Yaw += 360.f / kTurnTicks;
        g_turnYaw = view.Yaw;
        E::SetControlRotation(pc, view);
        ++g_turned;
        return;
    }
    LogCost("turning");
    Go(Step::OpenTools);
}

void OpenTools() {
    void* const pc = IM::LocalPlayerController();
    if (!pc || !IM::CursorShown(pc, g_cursorWas)) {
        Finish(RV::Outcome::Invalid, "the cursor bit was not read before the Tools window opened");
        return;
    }
    W::Open();
    if (!W::IsOpen()) {
        Finish(RV::Outcome::Invalid, "the Tools window did not open");
        return;
    }
    Go(Step::PressDeveloper);
}

void PressDeveloper() {
    void* button = nullptr;
    for (int place = 0; const char* const name = W::DevStripName(place); ++place)
        if (std::strcmp(name, "Developer") == 0) button = W::DevStrip().Button(place);
    if (Click(button, "the Developer tab")) Go(Step::PressOff);
}

void PressOff() {
    if (Click(ui::host_tools::developer::DevLabelsButton(), "the row's On check")) Go(Step::ReadOff);
}

// Step 3, after the first press.
void ReadOff() {
    if (!Painted(true, "no frame was presented after the press")) return;
    if (CF::ResolveFlag(CR::rows::object_overlay)) {
        Finish(RV::Outcome::Fail, "the On check was pressed and the object_overlay row still reads on");
        return;
    }
    const OL::View v = OL::Look();
    if (v.shown && (v.labels || Shows(v.totals))) {
        Finish(RV::Outcome::Fail, "the On check turned the row off and %d labels still stand", v.labels);
        return;
    }
    UE_LOGI("[OBJECT-LABELS-DRILL] step 3: the On check turned the row off and no label stands");
    g_refreshBase = OO::Current().refresh;
    Go(Step::PressOn);
}

void PressOn() {
    if (Click(ui::host_tools::developer::DevLabelsButton(), "the row's On check again")) Go(Step::ReadOn);
}

// Step 3, after the second press.
void ReadOn() {
    const bool on = CF::ResolveFlag(CR::rows::object_overlay);
    if (!Painted(!on || Rebuilt(), "the labels did not come back")) return;
    if (!on) {
        Finish(RV::Outcome::Fail, "the On check was pressed again and the object_overlay row still reads off");
        return;
    }
    const OL::View v = OL::Look();
    if (!v.shown || !v.box) {
        NoLabel();
        return;
    }
    UE_LOGI("[OBJECT-LABELS-DRILL] step 3: the On check turned the row on and %d labels stand", v.labels);
    W::Close("object labels drill");
    Go(Step::Look);
}

// Step 4: with the window closed the cursor bit is as it stood before it and the view turns on the controller's own
// look input, which the engine drops while look input is ignored.
void Look() {
    void* const pc = IM::LocalPlayerController();
    if (!g_turnFrom) {
        if (!Painted(!W::IsOpen(), "no frame was presented after the window closed")) return;
        bool shown = false;
        if (!pc || !IM::CursorShown(pc, shown)) {
            Finish(RV::Outcome::Invalid, "the cursor bit was not read after the Tools window closed");
            return;
        }
        if (shown != g_cursorWas) {
            Finish(RV::Outcome::Fail, "the Tools window closed and the cursor stayed");
            return;
        }
        g_lookWas = E::GetControlRotation(pc);
        if (!E::AddYawInput(pc, kLookInput)) {
            Finish(RV::Outcome::Invalid, "the controller's AddYawInput did not run");
            return;
        }
        g_turnFrom = FG::Serial() + 1;
        return;
    }
    if (!pc || ui::pause_menu_state::IsPauseMenuOpen() || coop::input::input_owner::CoverUp()) {
        Finish(RV::Outcome::Invalid, "the world left play while the view was turning");
        return;
    }
    const float yaw = E::GetControlRotation(pc).Yaw;
    const bool turned = std::fabs(std::remainder(yaw - g_lookWas.Yaw, 360.f)) > kLookDegrees;
    if (!turned && FG::Serial() < g_turnFrom + kLookFrames) {
        Within("no frames were presented after the look input");
        return;
    }
    UE_LOGI("[OBJECT-LABELS-DRILL] step 4: the window closed and the cursor is as before; yaw %.2f -> %.2f", g_lookWas.Yaw,
            yaw);
    if (!turned) {
        Finish(RV::Outcome::Fail, "the view did not turn after the Tools window closed");
        return;
    }
    E::SetControlRotation(pc, g_lookWas);  // the picture is of the view the labels were read in
    Go(Step::Picture);
}

void PictureAndPass() {
    if (!Painted(true, "no frame was presented after the window closed")) return;
    const bool shot = harness::screenshot::CaptureNamed(L"object-labels.png");
    UE_LOGW("rig: SHOT-READY object-labels -> coop-screenshots/object-labels.png saved=%d", shot ? 1 : 0);
    Finish(RV::Outcome::Pass, "the totals line and the nearest label stood with its class at its object, the net line left "
                              "and returned with its row, the Tools window's On check took the labels off and back, and closing it gave the "
                              "cursor and the look back");
}

// Any thread.
void OnMilestone(const char* milestone) {
    if (std::strcmp(milestone, "hosting") == 0) g_hosting.store(true, std::memory_order_release);
}

}  // namespace

void Install() {
    if (!Armed()) return;
    coop::dev::presented_frame::Need("frame_gaps/object_labels_drill");
    coop::rig_ready::milestones.Add(&OnMilestone);
}

void Tick() {
    if (!Armed() || g_step == Step::Done || !g_hosting.load(std::memory_order_acquire)) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    switch (g_step) {
    case Step::Start: Start(); return;
    case Step::Stands: Stands(); return;
    case Step::NetOff: NetOff(); return;
    case Step::NetOn: NetOn(); return;
    case Step::Cost: CostStanding(); return;
    case Step::CostTurning: CostTurning(); return;
    case Step::OpenTools: OpenTools(); return;
    case Step::PressDeveloper: PressDeveloper(); return;
    case Step::PressOff: PressOff(); return;
    case Step::ReadOff: ReadOff(); return;
    case Step::PressOn: PressOn(); return;
    case Step::ReadOn: ReadOn(); return;
    case Step::Look: Look(); return;
    case Step::Picture: PictureAndPass(); return;
    case Step::Done: return;
    }
}

}  // namespace coop::dev::object_labels_drill
