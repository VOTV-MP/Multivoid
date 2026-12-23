// coop/dev/host_tools_drill_world.cpp -- see coop/dev/host_tools_drill_shared.h. The World tab: points by a preset and by a
// typed amount, added and taken back; the clock set, read at both peers and put back; the snow on and off.

#include "host_tools_drill_shared.h"

#include "coop/dev/drill_chat.h"
#include "coop/dev/force_weather.h"
#include "coop/dev/set_clock.h"
#include "ui/host_tools/host_tools_world.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/economy.h"

#include <cstdlib>
#include <string>

namespace coop::dev::host_tools_drill {
namespace {

namespace DC = coop::dev::drill_chat;
namespace FW = coop::dev::force_weather;
namespace RV = coop::rig_verdict;
namespace SC = coop::dev::set_clock;
namespace WD = ui::host_tools::world;

using Box = WD::DevField;

// The world goes on while a set clock is read: this many game minutes past the set time still is it.
constexpr int kClockLeewayMin = 20;

// ---- the points -------------------------------------------------------------------------------------------------------------

// The balance the tab shows and the game's own agree on `want`.
bool Balance(int want) {
    int shown = 0;
    int32_t real = 0;
    return WD::DevShownPoints(shown) && ue_wrap::economy::ReadPoints(&real) && shown == want && real == want;
}

// Takes the balance as the base of a step and presses its button.
void PressPoints(void* button, const char* what) {
    if (g.sub == 0) {
        int32_t real = 0;
        if (!Enabled(button) || !ue_wrap::economy::ReadPoints(&real)) return;
        if (!g.saved.points) g.saved.points = real;
        g.points = real;
        g.sub = 1;
    }
    if (Press(button, what)) Next();
}

void PointSteps(Step step) {
    const std::string typed = std::to_string(kAmount);
    switch (step) {
    case Step::PointsAdd: PressPoints(WD::DevStepButton(kPoints), "a points button"); return;
    case Step::PointsAdded:
        if (!AwaitSlow(Balance(g.points + kPoints), "+%d was pressed and the balance does not read %d", kPoints,
                       g.points + kPoints))
            return;
        g.points += kPoints;
        Next();
        return;
    case Step::PointsTake:
        if (g.sub == 0) {
            if (!Enabled(WD::DevStepButton(-kPoints))) return;
            g.sub = 1;
        }
        if (Press(WD::DevStepButton(-kPoints), "a points button")) Next();
        return;
    case Step::PointsTaken:
        if (!AwaitSlow(Balance(g.points - kPoints), "-%d was pressed and the balance does not read %d again", kPoints,
                       g.points - kPoints))
            return;
        g.saved.points.reset();
        UE_LOGI("host_tools_drill: host: the World tab added %d points and took them back", kPoints);
        Next();
        return;
    case Step::AmountType:
        if (Retype(WD::DevBox(Box::Amount), WD::DevText(Box::Amount), typed.c_str(), "the amount box")) Next();
        return;
    case Step::AmountAdd:
        if (g.sub == 0 &&
            !Await(WD::DevText(Box::Amount) == typed, "%s typed in the amount box reads '%s'", typed.c_str(),
                   WD::DevText(Box::Amount).c_str()))
            return;
        PressPoints(WD::DevAddButton(), "the Add button");
        return;
    case Step::AmountAdded:
        if (!AwaitSlow(Balance(g.points + kAmount), "Add was pressed and the balance does not read %d", g.points + kAmount))
            return;
        Next();
        return;
    case Step::AmountRemove:
        if (g.sub == 0) {
            if (!Enabled(WD::DevRemoveButton())) return;
            g.sub = 1;
        }
        if (Press(WD::DevRemoveButton(), "the Remove button")) Next();
        return;
    case Step::AmountRemoved:
        if (!AwaitSlow(Balance(g.points), "Remove was pressed and the balance does not read %d again", g.points)) return;
        g.saved.points.reset();
        UE_LOGI("host_tools_drill: host: Add and Remove moved %d points, %d as before", kAmount, g.points);
        Next();
        return;
    default:
        return;
    }
}

// ---- the clock --------------------------------------------------------------------------------------------------------------

bool ReadClock(Clock& out) {
    float fraction = 0.f;
    return SC::ReadCurrent(out.hour, out.minute, out.day, fraction);
}

int Past(const Clock& now, int hour, int minute) { return (now.hour * 60 + now.minute) - (hour * 60 + minute); }

// The clock stands at `want`, or a little past it.
bool ClockAt(const Clock& want) {
    Clock now;
    if (!ReadClock(now)) return false;
    const int past = Past(now, want.hour, want.minute);
    return now.day == want.day && past >= 0 && past <= kClockLeewayMin;
}

// Clicks Set once the hour and minute boxes read `hour` and `minute`.
void PressSet(int hour, int minute) {
    if (g.sub == 0) {
        if (!Await(WD::DevText(Box::Hour) == std::to_string(hour) && WD::DevText(Box::Minute) == std::to_string(minute),
                   "the clock's boxes read '%s' and '%s'", WD::DevText(Box::Hour).c_str(),
                   WD::DevText(Box::Minute).c_str()))
            return;
        g.saved.clock = g.clockWas;
        g.sub = 1;
    }
    if (Press(WD::DevSetButton(), "the clock's Set button")) Next();
}

void TypeClockBox(Box box, int value, const char* what) {
    if (Retype(WD::DevBox(box), WD::DevText(box), std::to_string(value).c_str(), what)) Next();
}

void ClockSteps(Step step) {
    switch (step) {
    case Step::ClockHour:
        if (g.sub == 0) {
            if (!ReadClock(g.clockWas)) return;
            // Set writes the day box too, which holds the day the tab first read.
            if (WD::DevText(Box::Day) != std::to_string(g.clockWas.day)) {
                Finish(RV::Outcome::Invalid, "the day turned since the tab filled its boxes");
                return;
            }
            g.clockHour = g.clockWas.hour >= 2 ? g.clockWas.hour - 2 : g.clockWas.hour + 2;
        }
        TypeClockBox(Box::Hour, g.clockHour, "the hour box");
        return;
    case Step::ClockMinute: TypeClockBox(Box::Minute, 0, "the minute box"); return;
    case Step::ClockSet: PressSet(g.clockHour, 0); return;
    case Step::ClockStands: {
        Clock now;
        ReadClock(now);
        if (!AwaitSlow(ClockAt(Clock{g.clockWas.day, g.clockHour, 0}), "Set was pressed at %02d:00 and the clock reads "
                       "day %d, %02d:%02d", g.clockHour, now.day, now.hour, now.minute))
            return;
        DC::Say(kClockLine + std::to_string(g.clockHour));
        Next();
        return;
    }
    case Step::ClockGuest:
        if (DC::SeenHas(kSawClock)) Next();
        return;
    case Step::BackHour: TypeClockBox(Box::Hour, g.clockWas.hour, "the hour box"); return;
    case Step::BackMinute: TypeClockBox(Box::Minute, g.clockWas.minute, "the minute box"); return;
    case Step::BackSet: PressSet(g.clockWas.hour, g.clockWas.minute); return;
    case Step::BackStands: {
        Clock now;
        ReadClock(now);
        if (!AwaitSlow(ClockAt(g.clockWas), "the clock was set back to %02d:%02d and reads %02d:%02d", g.clockWas.hour,
                       g.clockWas.minute, now.hour, now.minute))
            return;
        g.saved.clock.reset();
        UE_LOGI("host_tools_drill: host: the clock was set, the guest read it, and it was put back");
        Next();
        return;
    }
    default:
        return;
    }
}

// The guest's own clock shows the hour the host set.
void AwaitClock() {
    std::string hour;
    if (!DC::SeenRestOf(kClockLine, &hour)) return;
    Clock now;
    const bool read = ReadClock(now);
    const int past = Past(now, std::atoi(hour.c_str()), 0);
    if (!AwaitSlow(read && past >= 0 && past <= kClockLeewayMin, "the host set %s:00 and the guest's clock reads %02d:%02d",
                   hour.c_str(), now.hour, now.minute))
        return;
    UE_LOGI("host_tools_drill: guest: its clock reads %02d:%02d after the host set %s:00", now.hour, now.minute,
            hour.c_str());
    DC::Say(kSawClock);
    Next();
}

// ---- the snow ---------------------------------------------------------------------------------------------------------------

void SnowSteps(Step step) {
    bool snow = false;
    const bool read = GameSnow(snow);
    switch (step) {
    case Step::SnowPress:
        if (g.sub == 0) {
            if (!read) return;
            if (snow != FW::IsSnowOn()) {
                Finish(RV::Outcome::Invalid, "the square says %d and the game's snow is %d", FW::IsSnowOn() ? 1 : 0,
                       snow ? 1 : 0);
                return;
            }
            g.saved.snow = snow;
            g.sub = 1;
        }
        if (Press(WD::DevSnowButton(), "the Snow square")) Next();
        return;
    case Step::SnowOn:
        if (!AwaitSlow(read && g.saved.snow && snow != *g.saved.snow && FW::IsSnowOn() == snow,
                       "the Snow square was clicked: the game's snow is %d and the square %d", snow ? 1 : 0,
                       FW::IsSnowOn() ? 1 : 0))
            return;
        Next();
        return;
    case Step::SnowBack:
        if (Press(WD::DevSnowButton(), "the Snow square")) Next();
        return;
    case Step::SnowOff:
        if (!AwaitSlow(read && g.saved.snow && snow == *g.saved.snow && FW::IsSnowOn() == snow,
                       "the Snow square was clicked back: the game's snow is %d and the square %d", snow ? 1 : 0,
                       FW::IsSnowOn() ? 1 : 0))
            return;
        g.saved.snow.reset();
        UE_LOGI("host_tools_drill: host: the Snow square turned the snow and put it back");
        Next();
        return;
    default:
        return;
    }
}

}  // namespace

bool WorldStep(Step step) {
    switch (step) {
    case Step::PressWorld:
        if (Press(TabButton("World"), "the World tab")) Next();
        return true;
    case Step::DrawnWorld:
        if (CurrentTab() == "World" && WD::DevClockShown() != IsHost()) {
            Finish(RV::Outcome::Fail, "the World tab's clock stands %d for a %s", WD::DevClockShown() ? 1 : 0, RoleName());
            return true;
        }
        DrawnStep("World");
        return true;
    case Step::PointsAdd:
    case Step::PointsAdded:
    case Step::PointsTake:
    case Step::PointsTaken:
    case Step::AmountType:
    case Step::AmountAdd:
    case Step::AmountAdded:
    case Step::AmountRemove:
    case Step::AmountRemoved: PointSteps(step); return true;
    case Step::ClockHour:
    case Step::ClockMinute:
    case Step::ClockSet:
    case Step::ClockStands:
    case Step::ClockGuest:
    case Step::BackHour:
    case Step::BackMinute:
    case Step::BackSet:
    case Step::BackStands: ClockSteps(step); return true;
    case Step::AwaitClock: AwaitClock(); return true;
    case Step::SnowPress:
    case Step::SnowOn:
    case Step::SnowBack:
    case Step::SnowOff: SnowSteps(step); return true;
    default: return false;
    }
}

}  // namespace coop::dev::host_tools_drill
