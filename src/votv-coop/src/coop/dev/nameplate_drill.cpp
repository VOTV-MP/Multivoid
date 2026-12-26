// coop/dev/nameplate_drill.cpp -- see coop/dev/nameplate_drill.h.

#include "coop/dev/nameplate_drill.h"

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/chat_drill_bubble.h"
#include "coop/dev/command_drill.h"
#include "nameplate_drill_detail.h"
#include "coop/dev/nameplate_drill_hold.h"
#include "coop/dev/nameplate_drill_style.h"
#include "coop/dev/nameplate_stage.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/plate_style.h"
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
#include "ue_wrap/core/types.h"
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

namespace coop::dev::nameplate_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace U = ue_wrap::umg;
using ue_wrap::FVector2D;

constexpr float kCentreTolPx = 40.f;   // how far the plate's centre may sit from the head's x
constexpr float kBottomSlackPx = 4.f;  // how far below the head the plate's bottom edge may reach
// The head must be this far inside the view, so the plate's own clamp to the viewport does not move it: the margins are the
// plate's half width (a long nick) and its height, with room.
constexpr float kInsideX = 200.f, kInsideTop = 120.f, kInsideBottom = 20.f;

uint64_t g_tick = 0;               // game ticks this drill has run (the frame number of a reading and of its shot)
coop::nameplate::Snapshot g_snap;  // game thread only: too large to sit on the stack every tick
int g_still = 0;                   // consecutive ticks the projected head moved at most a pixel
bool g_headSeen = false;
float g_headX = 0.f, g_headY = 0.f;

}  // namespace

uint64_t TickCount() { return g_tick; }

const coop::nameplate::Plate* SlotPlate() {
    coop::nameplate::GetSnapshot(g_snap);
    for (int i = 0; i < g_snap.count; ++i)
        if (g_snap.plates[i].slot == kSlot) return &g_snap.plates[i];
    return nullptr;
}

const coop::nameplate::Plate* PlateInView() {
    const coop::nameplate::Plate* p = SlotPlate();
    FVector2D vp{};
    if (!p || !p->onScreen || p->alpha <= 0.02f || !E::GetViewportSize(vp)) return nullptr;
    const bool inside = p->x >= kInsideX && p->x <= vp.X - kInsideX && p->y >= kInsideTop && p->y <= vp.Y - kInsideBottom;
    return inside ? p : nullptr;
}

// Once per host tick: how long the projected head has stood still.
void TrackHead() {
    ++g_tick;
    const coop::nameplate::Plate* p = PlateInView();
    if (!p) {
        g_still = 0;
        g_headSeen = false;
        return;
    }
    if (g_headSeen && std::fabs(p->x - g_headX) <= 1.f && std::fabs(p->y - g_headY) <= 1.f) ++g_still;
    else g_still = 0;
    g_headX = p->x;
    g_headY = p->y;
    g_headSeen = true;
}

bool HeadStill() { return g_still >= kStillTicks; }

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

// The snapshot's head and the plate's rect (both viewport pixels), where Slate laid it out (absolute desktop space), the DPI scale,
// and the distance the plate's size and fade come from.
void LogReading(const char* which, const coop::nameplate::Plate& pl, const Reading& r) {
    UE_LOGW("[NAMEPLATE-DRILL] %s tick=%llu viewport=(%.0f,%.0f) dpi=%.3f px=(%.0f,%.0f %.0fx%.0f) cached=(%.0f,%.0f %.0fx%.0f) "
            "head=(%.0f,%.0f) scale=%.2f dist=%.0fcm vis=%u nick='%s' health=%d",
            which, static_cast<unsigned long long>(g_tick), static_cast<double>(r.viewport.X), static_cast<double>(r.viewport.Y),
            static_cast<double>(r.dpi), static_cast<double>(r.pixTopLeft.X), static_cast<double>(r.pixTopLeft.Y),
            static_cast<double>(r.pixSize.X), static_cast<double>(r.pixSize.Y), static_cast<double>(r.absTopLeft.X),
            static_cast<double>(r.absTopLeft.Y), static_cast<double>(r.absSize.X), static_cast<double>(r.absSize.Y),
            static_cast<double>(pl.x), static_cast<double>(pl.y), static_cast<double>(pl.scale), static_cast<double>(pl.distCm),
            static_cast<unsigned>(r.vis), ue_wrap::log::Name(pl.nick).c_str(), pl.healthPct);
}

void ShootNamed(const std::string& name) {
    const std::wstring file = std::wstring(name.begin(), name.end()).append(L".png");
    const bool shot = harness::screenshot::CaptureNamed(file.c_str());
    UE_LOGW("rig: SHOT-READY %s -> coop-screenshots/%ls tick=%llu saved=%d", name.c_str(), file.c_str(),
            static_cast<unsigned long long>(g_tick), shot ? 1 : 0);
}

namespace {
bool Why(char* why, size_t n, const char* text) {
    std::snprintf(why, n, "%s", text);
    return false;
}
}  // namespace

bool JudgePosition(const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts, const Reading& r, bool& invalid, char* why,
                   size_t whyLen) {
    invalid = false;
    bool inViewport = false;
    if (!U::IsInViewport(parts.root, inViewport)) { invalid = true; return Why(why, whyLen, "IsInViewport could not be read"); }
    if (!inViewport) return Why(why, whyLen, "the plate is not on the viewport");

    if (r.vis == 0xFF) { invalid = true; return Why(why, whyLen, "the plate's visibility could not be read"); }
    if (r.vis != 0 && r.vis != 3 && r.vis != 4) {
        std::snprintf(why, whyLen, "the plate's visibility is %u, not a visible one", static_cast<unsigned>(r.vis));
        return false;
    }

    std::wstring text;
    if (!ui::mod_settings::calls::GetText(parts.nick, L"TextBlock", L"GetText", text)) {
        invalid = true;
        return Why(why, whyLen, "the plate's nick text could not be read");
    }
    const std::wstring want = coop::text::FromUtf8Lossy(pl.nick);
    if (text != want) {
        std::snprintf(why, whyLen, "the nick reads '%s', the peer is '%s'",
                      ue_wrap::log::Name(ui::mod_settings::calls::Narrow(text)).c_str(), ue_wrap::log::Name(pl.nick).c_str());
        return false;
    }

    // Both are viewport pixels: the plate's rect from the engine, the head from the projection.
    const float cx = r.pixTopLeft.X + r.pixSize.X * 0.5f, bottom = r.pixTopLeft.Y + r.pixSize.Y;
    if (std::fabs(cx - pl.x) > kCentreTolPx) {
        std::snprintf(why, whyLen, "the plate's centre x is %.0f px, the head's is %.0f (more than %.0f px apart)", static_cast<double>(cx),
                      static_cast<double>(pl.x), static_cast<double>(kCentreTolPx));
        return false;
    }
    if (bottom > pl.y + kBottomSlackPx) {
        std::snprintf(why, whyLen, "the plate's bottom is at y %.0f px, below the head's %.0f", static_cast<double>(bottom),
                      static_cast<double>(pl.y));
        return false;
    }
    return true;
}

}  // namespace coop::dev::nameplate_drill::detail

namespace coop::dev::nameplate_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace style = coop::dev::nameplate_drill_style;
namespace hold = coop::dev::nameplate_drill_hold;
namespace stage = coop::dev::nameplate_stage;
using detail::kSlot;
using detail::Reading;
using detail::Seen;

constexpr const char* kTag = "nameplate";
constexpr uint64_t kOnScreenBoundMs = 180000;  // from the host's stand to the plate on screen inside the view
constexpr uint64_t kLaidOutBoundMs = 60000;    // from the plate on screen to its widget laid out and the head still
constexpr uint64_t kLaterTicks = 120;          // game ticks from the check to the evidence-only second reading

constexpr const char* kStylesTag = "nameplate-styles";
constexpr const char* kHoldTag = "nameplate-hold";
constexpr const char* kBubbleTag = "nameplate-bubble";
constexpr uint64_t kBubbleReadyBoundMs = 180000;  // from the plate's verdict to the emoji table settled
constexpr uint64_t kBubbleSeenBoundMs = 60000;    // from the cue to the bubble drawn past its pop-in
constexpr uint64_t kClientPollMs = 100;

enum class Arm { Off, Green, Red, Bubble, Styles, Hold };

Arm WhichArm() {
    static const Arm a = [] {
        const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_drill);
        if (s == "green") return Arm::Green;
        if (s == "red") return Arm::Red;
        if (s == "bubble") return Arm::Bubble;
        if (s == "styles" || s == "styles_off_ignored") return Arm::Styles;   // the red is the styles walk (RedIgnoresOff)
        if (s == "hold") return Arm::Hold;
        return Arm::Off;
    }();
    return a;
}

enum class Step { Ready, Stage, OnScreen, LaidOut, Later, Styles, Hold, BubbleReady, BubbleSeen, Done };

Step g_step = Step::Ready;
const char* g_tag = kTag;           // the verdict's tag: the plate's, then the bubble's
bool g_clientDone = false;          // the client's part of the bubble arm is over
stage::Move g_stage;                // the host's move to its stand beside client 1
uint64_t g_clientPollMs = 0;
uint64_t g_stepMs = 0;
uint64_t g_laterAt = 0;             // the tick of the second reading
std::string g_stylesWhy;            // the styles or the hold arm's reason, kept between its ticks

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

void Say(RV::Outcome o, const char* fmt, ...) {
    char why[640];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    UE_LOGW("[NAMEPLATE-DRILL] %s -- %s", o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    RV::Say(g_tag, o, "%s", why);
    ue_wrap::log::Flush();
    g_step = Step::Done;
    style::StylesEnd();
    hold::HoldEnd();
}

// The verdict of an arm that runs on its own ticks, once it is known.
void SayRun(style::Run run) {
    switch (run) {
        case style::Run::Going: return;
        case style::Run::Pass: Say(RV::Outcome::Pass, "%s", g_stylesWhy.c_str()); return;
        case style::Run::Fail: Say(RV::Outcome::Fail, "%s", g_stylesWhy.c_str()); return;
        case style::Run::Invalid: Say(RV::Outcome::Invalid, "%s", g_stylesWhy.c_str()); return;
    }
}

// A picture of the window with its marker; the marker names the tick it was taken on, which the reading's line carries too.
void ShootBubble() { detail::ShootNamed("nameplate_drill_bubble"); }

// Judges what the engine holds of the plate against where the snapshot put the head. The first check that fails says FAIL.
// The reading is logged and the picture taken first, so every verdict, FAIL included, comes with the frame it was read in.
void Judge(const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts, const Reading& r) {
    detail::LogReading("check", pl, r);
    detail::ShootNamed("nameplate_drill");
    char why[200];
    bool invalid = false;
    if (!detail::JudgePosition(pl, parts, r, invalid, why, sizeof(why))) {
        Say(invalid ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s", why);
        return;
    }
    // What the viewer's style names of the plate, at the snapshot's health: the elements present and absent, the health element's
    // text or fill, the stat numbers.
    if (!style::Check(parts, coop::plate_style::Current(), pl.healthPct, pl.foodPct, pl.sleepPct, pl.away, invalid, why, sizeof(why), 0)) {
        Say(invalid ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s", why);
        return;
    }
    Say(RV::Outcome::Pass, "in the viewport, visible, nick '%s', health %d%%, above the head and within 40 px of its x",
        ue_wrap::log::Name(pl.nick).c_str(), pl.healthPct);
    if (WhichArm() == Arm::Bubble) {   // the bubble's part follows the plate's verdict
        g_tag = kBubbleTag;
        Go(Step::BubbleReady);
        return;
    }
    g_step = Step::Later;   // the evidence-only second reading follows the verdict
    g_laterAt = detail::TickCount() + kLaterTicks;
}

// The host's stand beside client 1, looking at it (coop/dev/nameplate_stage).
void StepStage(uint64_t now) {
    char why[200];
    switch (stage::Step(g_stage, kSlot, g_stepMs, now, "[NAMEPLATE-DRILL]", detail::TickCount(), why, sizeof(why))) {
        case stage::State::Going: return;
        case stage::State::Stood: Go(Step::OnScreen); return;
        case stage::State::Invalid: Say(RV::Outcome::Invalid, "%s", why); return;
    }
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
            static_cast<unsigned long long>(detail::TickCount()), pr.rows, pr.emotes, pr.effectEmotes, pr.animatedRuns);
    ShootBubble();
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

bool RedIgnoresOff() {
    static const bool red = coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_drill) == "styles_off_ignored";
    return red;
}

bool RedPlaceFraction() {
    static const bool red = WhichArm() == Arm::Hold &&
                            coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_hold_red) == "fraction";
    return red;
}

bool RedHoldRoot() {
    static const bool red = WhichArm() == Arm::Hold &&
                            coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_hold_red) == "bubble";
    return red;
}

bool RedLiftConstant() {
    static const bool red = WhichArm() == Arm::Hold &&
                            coop::config::ResolveEnum(::coop::config_registry::rows::nameplate_hold_red) == "lift";
    return red;
}

void Tick(coop::net::Session& session) {
    if (WhichArm() == Arm::Off || g_step == Step::Done) return;
    if (session.role() != coop::net::Role::Host) {   // the client plays no part but its lines in bubble and hold and the styles' cue
        if (WhichArm() == Arm::Bubble) TickClient(session);
        else if (WhichArm() == Arm::Styles) style::TickClient(session);
        else if (WhichArm() == Arm::Hold) hold::TickClient(session);
        else g_step = Step::Done;
        return;
    }
    if (g_stepMs == 0) {
        g_stepMs = ::GetTickCount64();
        if (WhichArm() == Arm::Styles) g_tag = kStylesTag;
        if (WhichArm() == Arm::Hold) g_tag = kHoldTag;
    }
    const uint64_t now = ::GetTickCount64();
    detail::TrackHead();

    switch (g_step) {
    case Step::Ready:
        if (coop::host_world_settle::Settled() && session.IsSlotWorldReady(kSlot)) Go(Step::Stage);
        return;
    case Step::Stage:
        StepStage(now);
        return;
    case Step::OnScreen:
        if (detail::PlateInView()) {
            Go(WhichArm() == Arm::Styles ? Step::Styles : WhichArm() == Arm::Hold ? Step::Hold : Step::LaidOut);
            return;
        }
        if (now - g_stepMs > kOnScreenBoundMs)
            Say(RV::Outcome::Invalid, "client 1's plate was not on screen inside the view within %llu s",
                static_cast<unsigned long long>(kOnScreenBoundMs / 1000));
        return;
    case Step::LaidOut: {
        // The event: Slate has laid the widget out after its placement (a collapsed widget has no cached geometry, a zero
        // rect) and the projected head has stood still, so the geometry read is of the plate as placed, in the tick the check
        // and its shot share.
        ui::nameplate_widget::Parts parts;
        Reading r;
        const coop::nameplate::Plate* pl = detail::PlateInView();
        const bool ready = pl && detail::HeadStill() && ui::nameplate_widget::PartsOf(kSlot, parts) && parts.shownTicks >= detail::kPresentedTicks &&
                           style::CaughtUp(parts, pl->healthPct);
        const Seen seen = ready ? detail::ReadPlate(parts, r) : Seen::NotLaidOut;
        if (seen == Seen::Ok) { Judge(*pl, parts, r); return; }
        if (seen == Seen::Unreadable) {
            Say(RV::Outcome::Invalid, "the plate is laid out and its rect in viewport pixels could not be read");
            return;
        }
        if (now - g_stepMs > kLaidOutBoundMs)
            Say(RV::Outcome::Invalid, "the plate was not shown, laid out and under a still head within %llu s",
                static_cast<unsigned long long>(kLaidOutBoundMs / 1000));
        return;
    }
    case Step::Later: {
        // Evidence only, taken after the verdict was said: the same reading and a second picture, to show whether the plate
        // moves relative to the head after the check. It says nothing about the outcome.
        if (detail::TickCount() < g_laterAt) return;
        g_step = Step::Done;
        ui::nameplate_widget::Parts parts;
        Reading r;
        const coop::nameplate::Plate* pl = detail::SlotPlate();
        if (!pl || !ui::nameplate_widget::PartsOf(kSlot, parts) || detail::ReadPlate(parts, r) != Seen::Ok) {
            UE_LOGW("[NAMEPLATE-DRILL] later tick=%llu: the plate could not be read", static_cast<unsigned long long>(detail::TickCount()));
            return;
        }
        detail::LogReading("later", *pl, r);
        detail::ShootNamed("nameplate_drill_later");
        return;
    }
    case Step::Styles:
        SayRun(style::StylesTick(now, g_stylesWhy));
        return;
    case Step::Hold:
        SayRun(hold::HoldTick(now, g_stylesWhy));
        return;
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
