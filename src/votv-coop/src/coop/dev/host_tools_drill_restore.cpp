// coop/dev/host_tools_drill_restore.cpp -- see coop/dev/host_tools_drill_shared.h. What the run changed goes back, on every
// ending: each thing to what was read before the run first touched it.

#include "host_tools_drill_shared.h"

#include "coop/cheats/cheat_request.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/director/director.h"
#include "coop/dev/force_weather.h"
#include "coop/dev/freecam.h"
#include "coop/dev/pos_hud.h"
#include "coop/dev/set_clock.h"
#include "coop/net/protocol.h"
#include "coop/world/weather_rain.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/host_tools/spawn_menu_tools.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/world/economy.h"

#include <utility>

namespace coop::dev::host_tools_drill {
namespace {

namespace A  = ue_wrap::atv;
namespace CH = coop::cheats;
namespace EB = ui::event_binds;
namespace FW = coop::dev::force_weather;
namespace GT = ue_wrap::game_thread;
namespace SC = coop::dev::set_clock;
namespace V  = ue_wrap::vitals;

void PutBack(const Saved& s) {
    if (s.food && !V::Write(V::Field::Food, *s.food)) UE_LOGW("host_tools_drill: the food could not be put back");
    int32_t points = 0;
    if (s.points && ue_wrap::economy::ReadPoints(&points) && points != *s.points) CH::AddPoints(*s.points - points);
    if (s.binds && EB::DevSaveBinds() != *s.binds) EB::DevRestoreBinds(*s.binds);
    if (s.clock) SC::SetClock(s.clock->day, s.clock->hour, s.clock->minute);
    bool snow = false;
    if (s.snow && GameSnow(snow) && snow != *s.snow) FW::SetSnow(*s.snow);
    if (s.camera && coop::dev::freecam::IsActive() != *s.camera) coop::dev::freecam::SetActive(*s.camera);
    if (s.readout && coop::dev::pos_hud::IsVisible() != *s.readout) coop::dev::pos_hud::SetVisible(*s.readout);
    if (!s.trap) return;
    for (void* atv : Actors(L"ATV_C")) {
        bool on = false;
        if (A::ReadTrap(atv, on) && on) A::WriteTrap(atv, false);
    }
}

}  // namespace

bool GameSnow(bool& on) {
    void* const cycle = coop::weather_rain::Cycle();
    if (!cycle) return false;
    coop::net::WeatherStatePayload now{};
    coop::weather_rain::ReadState(cycle, now);
    on = (now.flags & coop::net::weather_flags::kIsSnow) != 0;
    return true;
}

int Trapped(int& readable) {
    int armed = 0;
    readable = 0;
    for (void* atv : Actors(L"ATV_C")) {
        bool on = false;
        if (!A::ReadTrap(atv, on)) continue;
        ++readable;
        if (on) ++armed;
    }
    return armed;
}

void GiveBack() {
    const Saved& s = g.saved;
    if (s.food || s.points || s.binds || s.clock || s.snow || s.camera || s.readout || s.trap) {
        // Posted, so it runs behind any request a press has already posted.
        GT::Post([saved = std::move(g.saved)] { PutBack(saved); });
        g.saved = Saved{};
    }
    if (g.granted) coop::command_sync::Submit("reset net.allow_player_cheats");
    g.granted = false;
    if (g.cameraGiven) coop::command_sync::Submit("mv group default permission unset multivoid.dev.local.freecam");
    g.cameraGiven = false;
    if (g.menuFlipped) ui::host_tools::spawn_menu_tools::SetSwitch(g.menuWas);
    g.menuFlipped = false;
    if (g.walk && g.walk->state.load() == 0) coop::director::CancelBackgroundWalk(*g.walk);
    EB::CancelEventBindCapture();
    ui::host_tools::window::DevNoFollow(false);
}

}  // namespace coop::dev::host_tools_drill
