// coop/dev/bucket_drill_calendar.cpp -- the bucket drill does not depend on the host's date. From Dec 5 to Dec 31 the game's setJolly
// sets isChristmas, its Update Season forces winter, and every waterVolume_C is frozen, so no bucket can be filled by the game's own
// tick. The drill's host sets the `world.holidays` row to `none` for the session (holiday_sync writes it into the host's gamemode; the
// delta crosses to the clients) and puts the row back on every way out. The game runs Update Season, which freezes and thaws the water,
// once after a world's begin play, so a row written after that thaws nothing: the drill runs it again (CalendarThaw).
// See bucket_drill_stage.cpp (the wait for the thaw) and coop/world/holiday_sync.cpp.

#include "bucket_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/roster.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_singleton.h"

#include <string>

namespace coop::dev::bucket_drill::detail {

namespace {

bool g_tried = false;   // the row was looked at this run: forced, or already `none`
bool g_held = false;    // this drill wrote the row, so it puts it back
std::string g_prior;    // the row's value before the drill wrote it

}  // namespace

void CalendarForce() {
    if (g_tried || !coop::roster::LocalIsHost()) return;
    g_tried = true;
    namespace cfg = coop::config;
    const auto& row = coop::config_registry::rows::world_holidays;
    g_prior = cfg::ResolveString(row);
    if (g_prior == "none") {
        Fact("the host's world.holidays is already `none`: the calendar cannot freeze the water");
        return;
    }
    if (cfg::SetForSession(row, "none") == cfg::SetResult::Refused) {
        Fact("the session layer refused world.holidays=none (it held '%s'): the water is frozen on a winter date", g_prior.c_str());
        return;
    }
    g_held = true;
    Fact("world.holidays forced to `none` over the host's '%s': from Dec 5 to Dec 31 the game's winter freezes every water volume",
         g_prior.c_str());
}

void CalendarThaw() {
    void* const gm = coop::roster::LocalIsHost() ? ue_wrap::world_singleton::Gamemode() : nullptr;
    void* const fn = gm ? ue_wrap::reflection::FindFunction(ue_wrap::reflection::ClassOf(gm), L"Update Season") : nullptr;
    ue_wrap::ParamFrame f(fn);
    const bool ran = f.valid() && ue_wrap::Call(gm, f);   // its one parameter, the landscape's look, stays off
    Fact("the host's season update run again: %d", ran ? 1 : 0);
}

void CalendarRestore() {
    g_tried = false;
    if (!g_held) return;
    g_held = false;
    if (coop::config::SetForSession(coop::config_registry::rows::world_holidays, g_prior.c_str()) == coop::config::SetResult::Refused)
        Fact("the session layer refused putting world.holidays back to '%s'", g_prior.c_str());
    else
        Fact("world.holidays put back to '%s'", g_prior.c_str());
}

}  // namespace coop::dev::bucket_drill::detail
