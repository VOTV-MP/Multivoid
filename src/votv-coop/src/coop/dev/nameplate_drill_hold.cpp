// coop/dev/nameplate_drill_hold.cpp -- see coop/dev/nameplate_drill_hold.h.

#include "coop/dev/nameplate_drill_hold.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/nameplate_drill_skins.h"
#include "nameplate_drill_detail.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/plate_style.h"
#include "coop/player/players_registry.h"
#include "ui/nameplate_bubble.h"
#include "ui/nameplate_compose.h"
#include "ui/nameplate_widget.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_pixels.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>

namespace coop::dev::nameplate_drill_hold {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace PS = coop::plate_style;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace W  = ui::nameplate_widget;
namespace D  = coop::dev::nameplate_drill::detail;
using ue_wrap::FVector2D;

constexpr int kSlot = D::kSlot;                  // the client the host reads
constexpr int kSlideTicks = 240, kScaleTicks = 240;
constexpr float kSlideX = 0.13f, kSlideY = 0.09f;  // px a tick
constexpr float kScaleFrom = 1.f, kScaleTo = 0.6f;
constexpr int kStill = 5;                        // ticks running a reading must repeat before it is taken
constexpr long kMovedX = 20, kMovedY = 12;       // px the nick must have crossed in the slide for it to have proven anything
constexpr int kMinSteps = 5;                     // scale steps the plate must take while the scale slides
constexpr int kMinCompared = 60;                 // ticks of the slide, and of the scale part, that must have been compared
constexpr float kEdgePx = 40.f;                  // the head's distance from the edge in the bubble leg
constexpr float kFarPx = 12.f;                   // the same for the small plate, less than its body stands high
constexpr float kHeldSlackPx = 1.5f;             // how far a held body's edge may stand from the margin
constexpr long kInsideSlack = 1;                 // px of rounding allowed at the viewport's edge
constexpr uint8_t kCollapsed = 1;
constexpr uint64_t kBoundMs = 60000;             // no phase waits longer: past it the run is INVALID

enum class Ph { Start, Settle, Slide, Scale, Before, During, Gone, Skins };

struct Pt {
    long x = 0, y = 0;
    bool operator==(const Pt&) const = default;
};
struct Box {
    long l = 0, t = 0, r = 0, b = 0;
    bool operator==(const Box&) const = default;
};
// What the plate was told: a reading may move against the one before only where one of these did.
struct Told {
    float scale = 0.f;
    int food = 0, sleep = 0, health = 0, voice = 0;
    bool away = false;
    bool operator==(const Told&) const = default;
};
// One tick's reading: the nick's corner, the away picture's and the food number's from it, and what the plate was told.
struct Lock {
    Pt nick, away, food;
    Told told;
};

struct Spot {
    const char* name;
    std::string_view cue;
};
constexpr size_t kTopSpot = 0, kLeftSpot = 1, kFarSpot = 2;   // the spots of the bubble leg, in their order
constexpr Spot kSpots[] = {{"top", kTopCue}, {"left", kLeftCue}, {"far top", kFarCue}};

bool g_began = false;          // the style row and the seams were written (HoldEnd puts them back)
std::string g_presetWas;       // the style row's value before the drill wrote it
bool g_presetRead = false;     // that value was read; else HoldEnd puts the row's default back
Ph g_ph = Ph::Start;
uint64_t g_phMs = 0;           // when the phase began
W::DevHead g_head;             // the head handed to the plate
FVector2D g_viewport{};
int g_tick = 0;                // ticks in the slide or the scale part
Lock g_base, g_last;           // the reading each is compared with, and the one before this
Told g_told1, g_told2;         // what the plate was told at the two readings before
Pt g_slideFrom;                // the nick's corner when the slide began
int g_steps = 0;               // scale steps seen on the plate
int g_compared = 0;            // ticks of this phase held against the reading they started from
int g_still = 0;               // ticks running the awaited reading has repeated
size_t g_spot = 0;
Box g_before, g_body, g_bubble;

uint64_t g_clientPollMs = 0;
bool g_said[std::size(kSpots)] = {};   // the client has said the line for this cue

void Go(Ph ph, uint64_t now) {
    g_ph = ph;
    g_phMs = now;
    g_tick = 0;
    g_still = 0;
    g_compared = 0;
}

bool TopLeft(void* widget, Pt& out) {
    FVector2D tl{}, size{};
    if (!widget || !U::WidgetScreenRect(widget, tl, size) || size.X <= 0.f || size.Y <= 0.f) return false;
    out = Pt{std::lround(tl.X), std::lround(tl.Y)};
    return true;
}

bool PixelBox(void* widget, Box& out) {
    void* const ctx = E::GetWorldContext();
    FVector2D tl{}, size{};
    if (!widget || !ctx || !U::PixelRect(widget, ctx, tl, size) || size.X <= 0.f || size.Y <= 0.f) return false;
    out = Box{std::lround(tl.X), std::lround(tl.Y), std::lround(tl.X + size.X), std::lround(tl.Y + size.Y)};
    return true;
}

// The nick, the away picture and the food number, read in one tick, so they are of one layout.
bool ReadLock(Lock& out) {
    W::Parts parts;
    const coop::nameplate::Plate* const pl = D::SlotPlate();
    Pt away, food;
    if (!pl || !W::PartsOf(kSlot, parts) || !TopLeft(parts.nick, out.nick) || !TopLeft(parts.away, away) ||
        !TopLeft(parts.foodText, food))
        return false;
    out.away = Pt{away.x - out.nick.x, away.y - out.nick.y};
    out.food = Pt{food.x - out.nick.x, food.y - out.nick.y};
    out.told = Told{parts.scale, pl->foodPct, pl->sleepPct, pl->healthPct, pl->voiceIcon, pl->away};
    return true;
}

// Reads the plate and holds it against the reading before. The rects are the last frame's layout, so a change told at either of
// the two readings before still counts. Going while it holds.
Run Step(const char* part, std::string& why) {
    Lock now;
    if (!ReadLock(now)) {
        why = std::string("lockstep: the nick, the away picture and the food number could not be read at ") + part + " tick " +
              std::to_string(g_tick);
        return Run::Invalid;
    }
    if (now.told.scale != g_told1.scale) ++g_steps;
    if (now.told == g_told1 && now.told == g_told2) {
        ++g_compared;
        const bool awayHeld = now.away == g_base.away;
        if (!awayHeld || !(now.food == g_base.food)) {
            const Pt was = awayHeld ? g_base.food : g_base.away, is = awayHeld ? now.food : now.away;
            char buf[220];
            std::snprintf(buf, sizeof(buf),
                          "lockstep: at %s tick %d the %s stands (%ld, %ld) px from the nick, where it stood (%ld, %ld) with no "
                          "scale step between",
                          part, g_tick, awayHeld ? "food number" : "away picture", is.x, is.y, was.x, was.y);
            why = buf;
            return Run::Fail;
        }
    } else {
        g_base = now;
    }
    g_told2 = g_told1;
    g_told1 = now.told;
    g_last = now;
    return Run::Going;
}

// The head at the bubble leg's spot.
void StandAt(size_t spot) {
    g_head.x = spot == kLeftSpot ? kEdgePx : g_viewport.X * 0.5f;
    g_head.y = spot == kTopSpot ? kEdgePx : spot == kFarSpot ? kFarPx : g_viewport.Y * 0.5f;
    g_head.scale = spot == kFarSpot ? kScaleTo : kScaleFrom;
}

bool Begin(std::string& why) {
    if (!E::GetViewportSize(g_viewport) || g_viewport.X <= 0.f || g_viewport.Y <= 0.f) {
        why = "the viewport's size could not be read";
        return false;
    }
    g_began = true;
    g_presetRead = CF::ResolveFailClosed(CR::rows::ui_plate_preset, g_presetWas) == CF::FailClosedRead::Value;
    if (CF::SetValue(CR::rows::ui_plate_preset, PS::PresetToken(PS::PresetId::Hud)) == CF::SetResult::Refused) {
        why = "the style row refused the HUD stats style";
        return false;
    }
    ui::nameplate_compose::DevNeverCollapse(true);
    g_head = W::DevHead{kSlot, g_viewport.X * 0.5f, g_viewport.Y * 0.6f, kScaleFrom};
    W::DevSetHead(&g_head);
    return true;
}

// The event: the plate rebuilt to the HUD style, shown, and its reading the same for kStill ticks.
Run SettleTick(uint64_t now, std::string& why) {
    W::Parts parts;
    Lock l;
    const bool ready = W::PartsOf(kSlot, parts) && parts.spec == PS::Preset(PS::PresetId::Hud) &&
                       parts.shownTicks >= D::kPresentedTicks && ReadLock(l);
    g_still = ready && l.nick == g_last.nick && l.away == g_last.away && l.food == g_last.food && l.told == g_last.told ? g_still + 1 : 0;
    if (ready) g_last = l;
    if (g_still >= kStill) {
        g_base = l;
        g_told1 = g_told2 = l.told;
        g_slideFrom = l.nick;
        Go(Ph::Slide, now);
        return Run::Going;
    }
    if (now - g_phMs <= kBoundMs) return Run::Going;
    why = "lockstep: the HUD plate with its away picture and food number never stood still within " +
          std::to_string(kBoundMs / 1000) + " s";
    return Run::Invalid;
}

// A phase whose plate was told something new at nearly every tick compared nothing.
bool Compared(const char* part, int ticks, std::string& why) {
    if (g_compared >= kMinCompared) return true;
    why = "lockstep: only " + std::to_string(g_compared) + " of the " + part + "'s " + std::to_string(ticks) +
          " ticks could be compared, under " + std::to_string(kMinCompared);
    return false;
}

Run SlideTick(uint64_t now, std::string& why) {
    if (g_tick > 0) {
        const Run r = Step("slide", why);
        if (r != Run::Going) return r;
    }
    if (g_tick >= kSlideTicks + kStill) {
        const long dx = std::labs(g_last.nick.x - g_slideFrom.x), dy = std::labs(g_last.nick.y - g_slideFrom.y);
        if (dx < kMovedX || dy < kMovedY) {
            why = "lockstep: the slide moved the nick (" + std::to_string(dx) + ", " + std::to_string(dy) +
                  ") px on the screen, too little to prove anything";
            return Run::Invalid;
        }
        if (!Compared("slide", kSlideTicks, why)) return Run::Invalid;
        g_steps = 0;
        Go(Ph::Scale, now);
        return Run::Going;
    }
    ++g_tick;
    const int at = (std::min)(g_tick, kSlideTicks);
    g_head.x = g_viewport.X * 0.5f + kSlideX * static_cast<float>(at);
    g_head.y = g_viewport.Y * 0.6f + kSlideY * static_cast<float>(at);
    return Run::Going;
}

Run ScaleTick(uint64_t now, std::string& why) {
    if (g_tick > 0) {
        const Run r = Step("scale", why);
        if (r != Run::Going) return r;
    }
    if (g_tick >= kScaleTicks + kStill) {
        if (g_steps < kMinSteps) {
            why = "lockstep: the plate's scale stepped " + std::to_string(g_steps) + " times while the head's slid to 0.6";
            return Run::Invalid;
        }
        if (!Compared("scale", kScaleTicks, why)) return Run::Invalid;
        UE_LOGI("[NAMEPLATE-DRILL] lockstep holds: %d slide ticks, %d scale ticks, %d scale steps", kSlideTicks, kScaleTicks, g_steps);
        StandAt(g_spot);
        g_body = Box{};
        Go(Ph::Before, now);
        return Run::Going;
    }
    ++g_tick;
    const float t = static_cast<float>((std::min)(g_tick, kScaleTicks)) / static_cast<float>(kScaleTicks);
    g_head.scale = kScaleFrom + (kScaleTo - kScaleFrom) * t;
    return Run::Going;
}

// The bubble leg's rects at this tick: the body's, and the bubble's when it is drawn. False when a rect could not be read.
bool ReadBoxes(const W::Parts& parts, bool drawn, Box& body, Box& bubble) {
    bubble = Box{};
    return PixelBox(parts.body, body) && (!drawn || PixelBox(parts.bubble, bubble));
}

std::string Say(const Box& b) {
    return "(" + std::to_string(b.l) + ", " + std::to_string(b.t) + " to " + std::to_string(b.r) + ", " + std::to_string(b.b) + ")";
}

// Waits for the bubble to be drawn (`drawn`) or gone and its rects to repeat for kStill ticks. True when they have.
bool Stood(bool drawn) {
    W::Parts parts;
    Box body, bubble;
    bool ready = W::PartsOf(kSlot, parts) && parts.bubble && parts.shownTicks >= D::kPresentedTicks;
    if (ready) {
        const auto vis = U::WidgetVisibility(parts.bubble);
        ready = vis && (*vis != kCollapsed) == drawn && ReadBoxes(parts, drawn, body, bubble);
    }
    g_still = ready && body == g_body && bubble == g_bubble ? g_still + 1 : 0;
    if (ready) {
        g_body = body;
        g_bubble = bubble;
    }
    return g_still >= kStill;
}

Run Bound(uint64_t now, const std::string& what, std::string& why) {
    if (now - g_phMs <= kBoundMs) return Run::Going;
    why = std::string("bubble at the ") + kSpots[g_spot].name + " edge: " + what + " within " + std::to_string(kBoundMs / 1000) + " s";
    return Run::Invalid;
}

// The small plate's head is above where its body can stand, so the body is held: its top stands at the margin.
Run JudgeHeld(std::string& why) {
    W::Parts parts;
    FVector2D tl{}, size{};
    if (!W::PartsOf(kSlot, parts) || !U::PixelRect(parts.body, E::GetWorldContext(), tl, size)) {
        why = "the small plate's body could not be read";
        return Run::Invalid;
    }
    UE_LOGI("[NAMEPLATE-DRILL] small plate at the top edge: body top %.2f px, the margin %.0f", tl.Y, W::kMarginPx);
    if (std::fabs(tl.Y - W::kMarginPx) <= kHeldSlackPx) return Run::Going;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "the small plate held at the top edge stands with its body's top at %.2f px, the margin %.0f",
                  tl.Y, W::kMarginPx);
    why = buf;
    return Run::Fail;
}

Run BeforeTick(uint64_t now, std::string& why) {
    const coop::nameplate::Plate* const pl = D::SlotPlate();
    if (!pl || pl->bubbleAlpha > 0.f || !Stood(false)) return Bound(now, "the plate did not stand with no bubble", why);
    if (g_spot == kFarSpot) {
        const Run held = JudgeHeld(why);
        if (held != Run::Going) return held;
    }
    g_before = g_body;
    ui::nameplate_bubble::ArmProbe(kSlot, kLongLine);
    coop::chat_sync::QueueSend(std::string(kSpots[g_spot].cue));
    Go(Ph::During, now);
    return Run::Going;
}

Run DuringTick(uint64_t now, std::string& why) {
    const ui::nameplate_bubble::Probe probe = ui::nameplate_bubble::ReadProbe(kSlot);
    if (probe.seen && probe.failed) { why = "the bubble of the long line did not build"; return Run::Fail; }
    if (!probe.seen || !Stood(true)) return Bound(now, "client 1's long line was not drawn and still", why);
    const char* const spot = kSpots[g_spot].name;
    if (g_spot == kTopSpot) D::ShootNamed("nameplate_hold_bubble");
    UE_LOGI("[NAMEPLATE-DRILL] bubble at the %s edge: body %s before, %s under the bubble %s, rows=%u", spot, Say(g_before).c_str(),
            Say(g_body).c_str(), Say(g_bubble).c_str(), probe.rows);
    ui::nameplate_bubble::DisarmProbes();
    if (!(g_body == g_before)) {
        why = std::string("the bubble moved the plate at the ") + spot + " edge: its body stood at " + Say(g_before) +
              " and under the bubble at " + Say(g_body);
        return Run::Fail;
    }
    if (g_bubble.l < -kInsideSlack || g_bubble.t < -kInsideSlack ||
        g_bubble.r > std::lround(g_viewport.X) + kInsideSlack || g_bubble.b > std::lround(g_viewport.Y) + kInsideSlack) {
        why = std::string("the bubble at the ") + spot + " edge stands off the screen at " + Say(g_bubble) + " of " +
              std::to_string(std::lround(g_viewport.X)) + "x" + std::to_string(std::lround(g_viewport.Y));
        return Run::Fail;
    }
    Go(Ph::Gone, now);
    return Run::Going;
}

Run GoneTick(uint64_t now, std::string& why) {
    const coop::nameplate::Plate* const pl = D::SlotPlate();
    if (!pl || pl->bubbleAlpha > 0.f || !Stood(false)) return Bound(now, "the bubble did not go", why);
    if (!(g_body == g_before)) {
        why = std::string("the plate did not stand where it did after the bubble at the ") + kSpots[g_spot].name +
              " edge: " + Say(g_before) + " before, " + Say(g_body) + " after";
        return Run::Fail;
    }
    if (++g_spot >= std::size(kSpots)) {
        Go(Ph::Skins, now);
        return Run::Going;
    }
    StandAt(g_spot);
    Go(Ph::Before, now);
    return Run::Going;
}

}  // namespace

Run HoldTick(uint64_t now, std::string& why) {
    switch (g_ph) {
    case Ph::Start:
        if (!Begin(why)) return Run::Invalid;
        Go(Ph::Settle, now);
        return Run::Going;
    case Ph::Settle: return SettleTick(now, why);
    case Ph::Slide: return SlideTick(now, why);
    case Ph::Scale: return ScaleTick(now, why);
    case Ph::Before: return BeforeTick(now, why);
    case Ph::During: return DuringTick(now, why);
    case Ph::Gone: return GoneTick(now, why);
    case Ph::Skins: {
        const Run r = coop::dev::nameplate_drill_skins::SkinsTick(now, why);
        if (r == Run::Pass)
            why = "the away picture and the food number kept their place from the nick through the slide and between scale steps, "
                  "the small plate was held at the margin, the body stood still under every bubble, and " + why;
        return r;
    }
    }
    return Run::Going;
}

void HoldEnd() {
    if (!g_began) return;
    g_began = false;
    coop::dev::nameplate_drill_skins::SkinsEnd();
    W::DevSetHead(nullptr);
    ui::nameplate_compose::DevNeverCollapse(false);
    ui::nameplate_bubble::DisarmProbes();
    if (g_presetRead)
        CF::SetValue(CR::rows::ui_plate_preset, g_presetWas.c_str());
    else
        CF::ResetValue(CR::rows::ui_plate_preset);
}

void TickClient(coop::net::Session& session) {
    coop::dev::nameplate_drill_skins::TickClient(session);
    if (std::all_of(std::begin(g_said), std::end(g_said), [](bool said) { return said; })) return;
    const uint64_t now = ::GetTickCount64();
    if (now - g_clientPollMs < 100) return;
    g_clientPollMs = now;
    if (!coop::dev::command_drill::ClientReady(&session)) return;
    if (static_cast<int>(coop::players::Registry::Get().LocalPeerId()) != kSlot) {
        std::fill(std::begin(g_said), std::end(g_said), true);
        return;
    }
    bool seen[std::size(kSpots)] = {};
    const std::function<void(const coop::chat_feed::RowView&)> scan = [&seen](const coop::chat_feed::RowView& r) {
        for (size_t i = 0; i < std::size(kSpots); ++i)
            if (r.line.starts_with(kSpots[i].cue)) seen[i] = true;
    };
    coop::chat_feed::ForEachRow(scan);
    for (size_t i = 0; i < std::size(kSpots); ++i) {
        if (!seen[i] || g_said[i]) continue;
        g_said[i] = true;
        coop::chat_sync::QueueSend(std::string(kLongLine));
        UE_LOGI("[NAMEPLATE-DRILL] client said the long line for the %s edge", kSpots[i].name);
    }
}

}  // namespace coop::dev::nameplate_drill_hold
