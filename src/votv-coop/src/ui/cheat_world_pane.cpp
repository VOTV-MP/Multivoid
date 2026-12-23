// ui/cheat_world_pane.cpp -- F1 > Host tools > Time and weather: the weather and the clock.
//
// The host's own controls over the shared world, each a call into the module that owns it: the snow switch
// (coop/dev/force_weather) and the world clock (coop/dev/set_clock). The host writes the world and every client
// follows through the existing lanes; nothing here is sent by the pane. What acts on other players is on the pause
// menu's Players page (ui/pause_players), and what acts on the host's own body is in Myself (ui/player_tools_pane).

#include "ui/cheat_panes.h"

#include "coop/dev/dev_gate.h"
#include "coop/dev/force_weather.h"
#include "coop/dev/set_clock.h"
#include "l10n/l10n.h"
#include "ui/f1_search.h"
#include "ui/scale.h"

#include "imgui.h"

namespace ui::cheat_panes {
namespace {

using ui::scale::S;

const ui::f1_search::Entry kSearch[] = {
    {"Host tools", "Time and weather", "snow", L10N_MARK("Snow"), nullptr,
     "weather snowflakes white flakes winter sky falling blizzard cold everybody"},
    {"Host tools", "Time and weather", "weather", L10N_MARK("Weather"),
     L10N_MARK("Rain, fog and the rest of the weather are under Events > Weather."), "rain fog storm sky clouds"},
    {"Host tools", "Time and weather", "set_clock", L10N_MARK("Set clock"),
     L10N_MARK("Sets the game's own clock. Jumping the day forward runs every event scheduled in between at once."),
     "time hour minute day night midnight morning evening change clock date"},
    {"Host tools", "Time and weather", "sun_position", L10N_MARK("Sun position"),
     L10N_MARK("Only the sun's angle; the clock above is what events and the save follow."),
     "sun light angle dark bright day night ambient look sky"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

void Weather() {
    ImGui::SeparatorText(l10n::Label(l10n::T("Weather"), "weather"));
    ui::f1_search::Anchor("weather");
    bool on = coop::dev::force_weather::IsSnowOn();
    if (ImGui::Checkbox(l10n::Label(l10n::T("Snow"), "snow"), &on)) coop::dev::force_weather::SetSnow(on);
    ui::f1_search::Anchor("snow");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", l10n::T("(the clients follow)"));
    ImGui::TextDisabled("%s", l10n::T("Rain, fog and the rest of the weather are under Events > Weather."));
}

void Clock() {
    namespace SC = coop::dev::set_clock;
    ImGui::SeparatorText(l10n::Label(l10n::T("Clock"), "clock"));
    int hour = 0, minute = 0, day = 0;
    float frac = 0.f;
    if (!SC::ReadCurrent(hour, minute, day, frac)) {
        ImGui::TextDisabled("%s", l10n::T("The world clock is not available yet -- enter a world."));
        return;
    }
    char line[96];
    l10n::Fmt(line, sizeof(line), l10n::T("Now: day %1$d, %2$02d:%3$02d"), day, hour, minute);
    ImGui::TextUnformatted(line);
    static int sDay = -1, sHour = -1, sMin = -1;
    if (sDay < 0) { sDay = day; sHour = hour; sMin = minute; }   // seeded once from the live clock
    ImGui::SetNextItemWidth(S(90.f));
    ImGui::InputInt(l10n::Label(l10n::T("day"), "clock_day"), &sDay);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(S(74.f));
    ImGui::InputInt(l10n::Label(l10n::T("h"), "clock_hour"), &sHour);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(S(74.f));
    ImGui::InputInt(l10n::Label(l10n::T("m"), "clock_min"), &sMin);
    if (sDay < 1) sDay = 1;
    if (sHour < 0) sHour = 0;
    if (sHour > 23) sHour = 23;
    if (sMin < 0) sMin = 0;
    if (sMin > 59) sMin = 59;
    ImGui::SameLine();
    if (ImGui::Button(l10n::Label(l10n::T("Set clock"), "set_clock"))) SC::SetClock(sDay, sHour, sMin);
    ui::f1_search::Anchor("set_clock");
    // The warning is visible text, not a tooltip: this button acts at once on the shared world.
    ImGui::TextDisabled("%s", l10n::T("Sets the game's own clock. Jumping the day forward runs every event scheduled in "
                                      "between at once."));
    float f = frac;
    ImGui::SetNextItemWidth(S(260.f));
    if (ImGui::SliderFloat(l10n::Label(l10n::T("Sun position"), "sun_position"), &f, 0.0f, 0.999f, "%.3f"))
        SC::SetTimeFraction(f);   // live: dragging moves the sun
    ui::f1_search::Anchor("sun_position");
    ImGui::TextDisabled("%s", l10n::T("Only the sun's angle; the clock above is what events and the save follow."));
}

}  // namespace

void RenderWorld() {
    if (!coop::dev_gate::Allowed()) {
        ImGui::TextDisabled("%s", l10n::T("Only the host can do this."));
        return;
    }
    Weather();
    Clock();
}

}  // namespace ui::cheat_panes
