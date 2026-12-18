// coop/dev/nameplate_drill.cpp -- see coop/dev/nameplate_drill.h.

#include "coop/dev/nameplate_drill.h"

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/chat_drill_bubble.h"
#include "coop/dev/command_drill.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/nameplate_bubble.h"
#include "ui/nameplate_widget.h"

#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"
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
constexpr float kBottomSlackPx = 4.f;          // how far below the head the plate's bottom edge may reach
constexpr uint64_t kLaterTicks = 120;          // game ticks from the check to the evidence-only second reading
constexpr float kHealthTol = 0.011f;           // one percent: the bar's value is the snapshot's integer percent
// The head must be this far inside the view, so the plate's own clamp to the viewport does not move it: the margins are the
// plate's half width (a long nick) and its height, with room.
constexpr float kInsideX = 200.f, kInsideTop = 120.f, kInsideBottom = 20.f;

constexpr const char* kBubbleTag = "nameplate-bubble";
constexpr uint64_t kBubbleReadyBoundMs = 180000;  // from the plate's verdict to the emoji table settled
constexpr uint64_t kBubbleSeenBoundMs = 60000;    // from the cue to the bubble drawn past its pop-in
constexpr uint64_t kClientPollMs = 100;

enum class Arm { Off, Green, Red, Bubble };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_drill);
        if (s == "green") return Arm::Green;
        if (s == "red") return Arm::Red;
        if (s == "bubble") return Arm::Bubble;
        return Arm::Off;
    }();
    return a;
}

enum class Step { Ready, OnScreen, LaidOut, Later, BubbleReady, BubbleSeen, Done };

Step g_step = Step::Ready;
const char* g_tag = kTag;           // the verdict's tag: the plate's, then the bubble's
bool g_clientDone = false;          // the client's part of the bubble arm is over
uint64_t g_clientPollMs = 0;
uint64_t g_stepMs = 0;
uint64_t g_tick = 0;                // game ticks this drill has run (the frame number of a reading and of its shot)
uint64_t g_laterAt = 0;             // the tick of the second reading
coop::nameplate::Snapshot g_snap;   // game thread only: too large to sit on the stack every tick

// What one reading holds of the plate: where Slate laid it out (absolute desktop space) and the same rect in viewport pixels.
struct Reading {
    FVector2D viewport{}, absTopLeft{}, absSize{}, pixTopLeft{}, pixSize{};
    float dpi = -1.f;
    uint8_t vis = 0;
};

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
    RV::Say(g_tag, o, "%s", why);
    ue_wrap::log::Flush();
    g_step = Step::Done;
}

// Client 1's plate in the host's snapshot, wherever it is; null when the snapshot has none.
const coop::nameplate::Plate* SlotPlate() {
    coop::nameplate::GetSnapshot(g_snap);
    for (int i = 0; i < g_snap.count; ++i)
        if (g_snap.plates[i].slot == kSlot) return &g_snap.plates[i];
    return nullptr;
}

// The same plate, when it is on screen and its head is inside the view; null otherwise.
const coop::nameplate::Plate* PlateInView() {
    const coop::nameplate::Plate* p = SlotPlate();
    FVector2D vp{};
    if (!p || !p->onScreen || p->alpha <= 0.02f || !E::GetViewportSize(vp)) return nullptr;
    const bool inside = p->x >= kInsideX && p->x <= vp.X - kInsideX && p->y >= kInsideTop && p->y <= vp.Y - kInsideBottom;
    return inside ? p : nullptr;
}

enum class Seen { NotLaidOut, Unreadable, Ok };

// Where the plate stands now. NotLaidOut while Slate holds no geometry for it (a collapsed or just-added widget has none);
// Unreadable when the geometry exists and a read of its viewport pixels failed, which waiting does not change.
Seen ReadPlate(const ui::nameplate_widget::Parts& parts, Reading& r) {
    if (!U::WidgetScreenRect(parts.root, r.absTopLeft, r.absSize) || r.absSize.X <= 0.f || r.absSize.Y <= 0.f)
        return Seen::NotLaidOut;
    void* const ctx = E::GetWorldContext();
    if (!ctx || !E::GetViewportSize(r.viewport) || !U::PixelRect(parts.root, ctx, r.pixTopLeft, r.pixSize) ||
        !U::ViewportScale(ctx, r.dpi))
        return Seen::Unreadable;
    r.vis = U::WidgetVisibility(parts.root).value_or(0xFF);
    return Seen::Ok;
}

// One line with everything the verdict stands on: the snapshot's head and the plate's rect (both viewport pixels), where
// Slate laid it out (absolute desktop space), the DPI scale, and the distance the plate's size and fade come from.
void LogReading(const char* which, const coop::nameplate::Plate& pl, const Reading& r) {
    UE_LOGW("[NAMEPLATE-DRILL] %s tick=%llu viewport=(%.0f,%.0f) dpi=%.3f px=(%.0f,%.0f %.0fx%.0f) cached=(%.0f,%.0f %.0fx%.0f) "
            "head=(%.0f,%.0f) scale=%.2f dist=%.0fcm vis=%u nick='%s' health=%d",
            which, static_cast<unsigned long long>(g_tick), static_cast<double>(r.viewport.X), static_cast<double>(r.viewport.Y),
            static_cast<double>(r.dpi), static_cast<double>(r.pixTopLeft.X), static_cast<double>(r.pixTopLeft.Y),
            static_cast<double>(r.pixSize.X), static_cast<double>(r.pixSize.Y), static_cast<double>(r.absTopLeft.X),
            static_cast<double>(r.absTopLeft.Y), static_cast<double>(r.absSize.X), static_cast<double>(r.absSize.Y),
            static_cast<double>(pl.x), static_cast<double>(pl.y), static_cast<double>(pl.scale), static_cast<double>(pl.distCm),
            static_cast<unsigned>(r.vis), pl.nick, pl.healthPct);
}

// A picture of the window with its marker; the marker names the tick it was taken on, which the reading's line carries too.
void Shoot(const char* marker, const wchar_t* file) {
    const bool shot = harness::screenshot::CaptureNamed(file);
    UE_LOGW("rig: SHOT-READY %s -> coop-screenshots/%ls tick=%llu saved=%d", marker, file, static_cast<unsigned long long>(g_tick),
            shot ? 1 : 0);
}

// Judges what the engine holds of the plate against where the snapshot put the head. The first check that fails says FAIL.
// The reading is logged and the picture taken first, so every verdict, FAIL included, comes with the frame it was read in.
void Judge(const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts, const Reading& r) {
    LogReading("check", pl, r);
    Shoot("nameplate_drill", L"nameplate_drill.png");
    bool inViewport = false;
    if (!U::IsInViewport(parts.root, inViewport)) { Say(RV::Outcome::Invalid, "IsInViewport could not be read"); return; }
    if (!inViewport) { Say(RV::Outcome::Fail, "the plate is not on the viewport"); return; }

    if (r.vis == 0xFF) { Say(RV::Outcome::Invalid, "the plate's visibility could not be read"); return; }
    if (r.vis != 0 && r.vis != 3 && r.vis != 4) {
        Say(RV::Outcome::Fail, "the plate's visibility is %u, not a visible one", static_cast<unsigned>(r.vis));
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

    // Both are viewport pixels: the plate's rect from the engine, the head from the projection.
    const float cx = r.pixTopLeft.X + r.pixSize.X * 0.5f, bottom = r.pixTopLeft.Y + r.pixSize.Y;
    if (std::fabs(cx - pl.x) > kCentreTolPx) {
        Say(RV::Outcome::Fail, "the plate's centre x is %.0f px, the head's is %.0f (more than %.0f px apart)",
            static_cast<double>(cx), static_cast<double>(pl.x), static_cast<double>(kCentreTolPx));
        return;
    }
    if (bottom > pl.y + kBottomSlackPx) {
        Say(RV::Outcome::Fail, "the plate's bottom is at y %.0f px, below the head's %.0f", static_cast<double>(bottom),
            static_cast<double>(pl.y));
        return;
    }

    Say(RV::Outcome::Pass, "in the viewport, visible, nick '%s', bar %d%%, %.0f px from the head's x and above it", pl.nick,
        pl.healthPct, static_cast<double>(std::fabs(cx - pl.x)));
    if (WhichArm() == Arm::Bubble) {   // the bubble's part follows the plate's verdict
        g_tag = kBubbleTag;
        Go(Step::BubbleReady);
        return;
    }
    g_step = Step::Later;   // the evidence-only second reading follows the verdict
    g_laterAt = g_tick + kLaterTicks;
}

// The bubble arm's host half. The emoji table must be settled before the line is said (a shortcode is an emote only once
// its brush is known), so the probe is armed, and the cue said, after that.
void StepBubbleReady(uint64_t now) {
    const ue_wrap::chat_emoji::BrushState st = ue_wrap::chat_emoji::BrushTable();
    if (st == ue_wrap::chat_emoji::BrushState::Off) {
        Say(RV::Outcome::Fail, "the game's emoji table gave no brush, so no shortcode is an emote");
        return;
    }
    if (st == ue_wrap::chat_emoji::BrushState::Ready) {
        ui::nameplate_bubble::ArmProbe(kSlot, coop::dev::chat_drill_bubble::kBubbleLine);
        coop::chat_sync::QueueSend(std::string(coop::dev::chat_drill_bubble::kGoHead));
        Go(Step::BubbleSeen);
        return;
    }
    if (now - g_stepMs > kBubbleReadyBoundMs)
        Say(RV::Outcome::Invalid, "the emoji table did not settle within %llu s",
            static_cast<unsigned long long>(kBubbleReadyBoundMs / 1000));
}

// The event: a tick showed client 1's bubble past its pop-in. The picture is taken before the verdict, so a FAIL has it too.
void StepBubbleSeen(uint64_t now) {
    const ui::nameplate_bubble::Probe pr = ui::nameplate_bubble::ReadProbe(kSlot);
    if (!pr.seen) {
        if (now - g_stepMs > kBubbleSeenBoundMs)
            Say(RV::Outcome::Invalid, "client 1's bubble was not drawn past its pop-in within %llu s",
                static_cast<unsigned long long>(kBubbleSeenBoundMs / 1000));
        return;
    }
    UE_LOGW("[NAMEPLATE-DRILL] bubble tick=%llu rows=%u emotes=%u effect-emotes=%u animated-runs=%u",
            static_cast<unsigned long long>(g_tick), pr.rows, pr.emotes, pr.effectEmotes, pr.animatedRuns);
    Shoot("nameplate_drill_bubble", L"nameplate_drill_bubble.png");
    ui::nameplate_bubble::DisarmProbes();
    if (pr.failed) { Say(RV::Outcome::Fail, "the bubble did not build"); return; }
    if (pr.emotes == 0) { Say(RV::Outcome::Fail, "the bubble holds no emote"); return; }
    if (pr.effectEmotes == 0) { Say(RV::Outcome::Fail, "the bubble holds no emote with an effect"); return; }
    if (pr.animatedRuns == 0) { Say(RV::Outcome::Fail, "the bubble holds no animated run"); return; }
    Say(RV::Outcome::Pass, "the bubble over the plate holds %u rows, %u emotes (%u with an effect), %u animated runs", pr.rows,
        pr.emotes, pr.effectEmotes, pr.animatedRuns);
}

// The bubble arm's client half: client 1 says the line once the host's cue is in its feed. It judges nothing.
void TickClient(coop::net::Session& session) {
    if (g_clientDone) return;
    const uint64_t now = ::GetTickCount64();
    if (now - g_clientPollMs < kClientPollMs) return;
    g_clientPollMs = now;
    if (!coop::dev::command_drill::ClientReady(&session)) return;
    if (static_cast<int>(coop::players::Registry::Get().LocalPeerId()) != kSlot) { g_clientDone = true; return; }
    if (!coop::dev::chat_drill_bubble::SawGo()) return;
    coop::chat_sync::QueueSend(std::string(coop::dev::chat_drill_bubble::kBubbleLine));
    UE_LOGI("[NAMEPLATE-DRILL] client said the bubble line");
    g_clientDone = true;
}

}  // namespace

bool RedSkipPlace() {
    return WhichArm() == Arm::Red;
}

void Tick(coop::net::Session& session) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return;
    if (session.role() != coop::net::Role::Host) {   // the client plays no part but the bubble arm's line
        if (WhichArm() == Arm::Bubble) TickClient(session);
        else g_step = Step::Done;
        return;
    }
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    const uint64_t now = ::GetTickCount64();
    ++g_tick;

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
        // rect), so the geometry read is of the plate as placed, in the tick the check and its shot share.
        ui::nameplate_widget::Parts parts;
        Reading r;
        const coop::nameplate::Plate* pl = PlateInView();
        const Seen seen = pl && ui::nameplate_widget::PartsOf(kSlot, parts) && parts.shownTicks > 0 ? ReadPlate(parts, r)
                                                                                                  : Seen::NotLaidOut;
        if (seen == Seen::Ok) { Judge(*pl, parts, r); return; }
        if (seen == Seen::Unreadable) {
            Say(RV::Outcome::Invalid, "the plate is laid out and its rect in viewport pixels could not be read");
            return;
        }
        if (now - g_stepMs > kLaidOutBoundMs)
            Say(RV::Outcome::Invalid, "the plate was shown and never laid out within %llu s",
                static_cast<unsigned long long>(kLaidOutBoundMs / 1000));
        return;
    }
    case Step::Later: {
        // Evidence only, taken after the verdict was said: the same reading and a second picture, to show whether the plate
        // moves relative to the head after the check. It says nothing about the outcome.
        if (g_tick < g_laterAt) return;
        g_step = Step::Done;
        ui::nameplate_widget::Parts parts;
        Reading r;
        const coop::nameplate::Plate* pl = SlotPlate();
        if (!pl || !ui::nameplate_widget::PartsOf(kSlot, parts) || ReadPlate(parts, r) != Seen::Ok) {
            UE_LOGW("[NAMEPLATE-DRILL] later tick=%llu: the plate could not be read", static_cast<unsigned long long>(g_tick));
            return;
        }
        LogReading("later", *pl, r);
        Shoot("nameplate_drill_later", L"nameplate_drill_later.png");
        return;
    }
    case Step::BubbleReady:
        StepBubbleReady(now);
        return;
    case Step::BubbleSeen:
        StepBubbleSeen(now);
        return;
    case Step::Done:
        return;
    }
}

}  // namespace coop::dev::nameplate_drill
