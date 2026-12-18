// coop/dev/nameplate_drill.cpp -- see coop/dev/nameplate_drill.h.

#include "coop/dev/nameplate_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/nameplate_widget.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/widget_values.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace coop::dev::nameplate_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
using ue_wrap::FVector2D;

constexpr const char* kTag = "nameplate";
constexpr int kSlot = 1;                       // the client's slot on the host
constexpr uint64_t kOnScreenBoundMs = 180000;  // from both peers ready to the plate on screen inside the view
constexpr uint64_t kLaidOutBoundMs = 60000;    // from the plate on screen to its widget laid out
constexpr float kCentreTolPx = 40.f;           // how far the plate's centre may sit from the head's x
constexpr float kHealthTol = 0.011f;           // one percent: the bar's value is the snapshot's integer percent
// The head must be this far inside the view, so the plate's own clamp to the viewport does not move it: the margins are the
// plate's half width (a long nick) and its height, with room.
constexpr float kInsideX = 200.f, kInsideTop = 120.f, kInsideBottom = 20.f;

enum class Arm { Off, Green, Red };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_drill);
        if (s == "green") return Arm::Green;
        if (s == "red") return Arm::Red;
        return Arm::Off;
    }();
    return a;
}

enum class Step { Ready, OnScreen, LaidOut, Done };

Step g_step = Step::Ready;
uint64_t g_stepMs = 0;
coop::nameplate::Snapshot g_snap;   // game thread only: too large to sit on the stack every tick

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Say(RV::Outcome o, const char* fmt, ...) {
    char why[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    UE_LOGW("[NAMEPLATE-DRILL] %s -- %s", o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(kTag, o, "%s", why);
    ue_wrap::log::Flush();
    g_step = Step::Done;
}

// Client 1's plate in the host's snapshot, when it is on screen and its head is inside the view; null otherwise.
const coop::nameplate::Plate* PlateInView() {
    coop::nameplate::GetSnapshot(g_snap);
    FVector2D vp{};
    if (!E::GetViewportSize(vp)) return nullptr;
    for (int i = 0; i < g_snap.count; ++i) {
        const coop::nameplate::Plate& p = g_snap.plates[i];
        if (p.slot != kSlot || !p.onScreen || p.alpha <= 0.02f) continue;
        const bool inside = p.x >= kInsideX && p.x <= vp.X - kInsideX && p.y >= kInsideTop && p.y <= vp.Y - kInsideBottom;
        return inside ? &p : nullptr;
    }
    return nullptr;
}

// Reads what the engine holds of the plate and judges it. The first check that fails says FAIL.
void Judge(const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts, const FVector2D& topLeft,
           const FVector2D& size) {
    bool inViewport = false;
    if (!U::IsInViewport(parts.root, inViewport)) { Say(RV::Outcome::Invalid, "IsInViewport could not be read"); return; }
    if (!inViewport) { Say(RV::Outcome::Fail, "the plate is not on the viewport"); return; }

    const std::optional<uint8_t> vis = U::WidgetVisibility(parts.root);
    if (!vis) { Say(RV::Outcome::Invalid, "the plate's visibility could not be read"); return; }
    if (*vis != 0 && *vis != 3 && *vis != 4) {
        Say(RV::Outcome::Fail, "the plate's visibility is %u, not a visible one", static_cast<unsigned>(*vis));
        return;
    }

    std::wstring text;
    if (!ui::mod_settings::calls::GetText(parts.nick, L"TextBlock", L"GetText", text)) {
        Say(RV::Outcome::Invalid, "the plate's nick text could not be read");
        return;
    }
    const std::wstring want = coop::text::FromUtf8Lossy(pl.nick);
    if (text != want) {
        Say(RV::Outcome::Fail, "the nick reads '%s', the peer is '%s'", ui::mod_settings::calls::Narrow(text).c_str(), pl.nick);
        return;
    }

    float percent = 0.f;
    if (!U::ProgressPercent(parts.bar, percent)) { Say(RV::Outcome::Invalid, "the bar's percent could not be read"); return; }
    const float wantPercent = static_cast<float>(pl.healthPct) / 100.f;
    if (std::fabs(percent - wantPercent) > kHealthTol) {
        Say(RV::Outcome::Fail, "the bar reads %.3f, the snapshot's health is %.3f", static_cast<double>(percent),
            static_cast<double>(wantPercent));
        return;
    }

    FVector2D head{};
    if (!U::CursorToWidgetAbsolute(FVector2D{pl.x, pl.y}, head)) {
        Say(RV::Outcome::Invalid, "the projected head could not be converted to the geometry's space");
        return;
    }
    const float cx = topLeft.X + size.X * 0.5f, cy = topLeft.Y + size.Y * 0.5f;
    UE_LOGW("[NAMEPLATE-DRILL] head=(%.0f,%.0f) centre=(%.0f,%.0f) size=(%.0f,%.0f) vis=%u nick='%s' health=%d",
            static_cast<double>(head.X), static_cast<double>(head.Y), static_cast<double>(cx), static_cast<double>(cy),
            static_cast<double>(size.X), static_cast<double>(size.Y), static_cast<unsigned>(*vis), pl.nick, pl.healthPct);
    if (std::fabs(cx - head.X) > kCentreTolPx) {
        Say(RV::Outcome::Fail, "the plate's centre x is %.0f, the head's is %.0f (more than %.0f px apart)", static_cast<double>(cx),
            static_cast<double>(head.X), static_cast<double>(kCentreTolPx));
        return;
    }
    if (!(cy < head.Y)) {
        Say(RV::Outcome::Fail, "the plate's centre y is %.0f, not above the head's %.0f", static_cast<double>(cy), static_cast<double>(head.Y));
        return;
    }

    const bool shot = harness::screenshot::CaptureNamed(L"nameplate_drill.png");
    UE_LOGW("rig: SHOT-READY nameplate_drill -> coop-screenshots/nameplate_drill.png saved=%d", shot ? 1 : 0);
    Say(RV::Outcome::Pass, "in the viewport, visible, nick '%s', bar %d%%, centre %.0f px from the head's x and above it", pl.nick,
        pl.healthPct, static_cast<double>(std::fabs(cx - head.X)));
}

}  // namespace

bool RedSkipPlace() {
    return WhichArm() == Arm::Red;
}

void Tick(coop::net::Session& session) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return;
    if (session.role() != coop::net::Role::Host) { g_step = Step::Done; return; }   // the client plays no part
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t now = ::GetTickCount64();

    switch (g_step) {
    case Step::Ready:
        if (coop::host_world_settle::Settled() && session.IsSlotWorldReady(kSlot)) Go(Step::OnScreen);
        return;
    case Step::OnScreen:
        if (PlateInView()) { Go(Step::LaidOut); return; }
        if (now - g_stepMs > kOnScreenBoundMs)
            Say(RV::Outcome::Invalid, "client 1's plate was not on screen inside the view within %llu s",
                static_cast<unsigned long long>(kOnScreenBoundMs / 1000));
        return;
    case Step::LaidOut: {
        // The event: Slate has laid the widget out after its placement (a collapsed widget has no cached geometry, a zero
        // rect), so the geometry read is of the plate as placed.
        ui::nameplate_widget::Parts parts;
        FVector2D topLeft{}, size{};
        const coop::nameplate::Plate* pl = PlateInView();
        const bool laid = pl && ui::nameplate_widget::PartsOf(kSlot, parts) && parts.shownTicks > 0 &&
                          U::WidgetScreenRect(parts.root, topLeft, size) && size.X > 0.f && size.Y > 0.f;
        if (laid) { Judge(*pl, parts, topLeft, size); return; }
        if (now - g_stepMs > kLaidOutBoundMs)
            Say(RV::Outcome::Invalid, "the plate was shown and never laid out within %llu s",
                static_cast<unsigned long long>(kLaidOutBoundMs / 1000));
        return;
    }
    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::nameplate_drill
