// coop/dev/row_pen_hold.cpp -- see coop/dev/row_pen_hold.h.

#include "coop/dev/row_pen_hold.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/meadow_db_sync.h"  // DebugAway

#include "ue_wrap/core/log.h"

namespace coop::dev::row_pen_hold {

namespace {

bool g_signals = false;
bool g_mails = false;
bool g_away[3] = {};   // what a drill set, by Lane

bool* Flag(Lane lane) {
    if (lane == Lane::Signals) return &g_signals;
    return lane == Lane::Mails ? &g_mails : nullptr;
}

const char* Name(Lane lane) {
    if (lane == Lane::Signals) return "signals";
    return lane == Lane::Mails ? "mails" : "meadow";
}

}  // namespace

void Set(Lane lane, bool held) {
    bool* const flag = Flag(lane);
    if (!flag || *flag == held) return;
    *flag = held;
    if (held) UE_LOGI("[ASK-STUCK] HELD: the %s lane takes no incoming row here", Name(lane));
    else UE_LOGI("[ASK-STUCK] HELD: the %s lane let go", Name(lane));
}

bool Holds(Lane lane) {
    const bool* const flag = Flag(lane);
    return flag && *flag;
}

void SetAway(Lane lane, bool away) {
    // Ahead of the early return: the meadow lane's teardown clears its own switch behind this record.
    if (lane == Lane::Meadow) coop::meadow_db_sync::DebugAway(away);
    bool& set = g_away[static_cast<int>(lane)];
    if (set == away) return;
    set = away;
    if (away) UE_LOGI("[ASK-STUCK] AWAY: the %s list reads as away here", Name(lane));
    else UE_LOGI("[ASK-STUCK] AWAY: the %s list is back", Name(lane));
}

bool Away(Lane lane) { return g_away[static_cast<int>(lane)]; }

bool EdgeOffRed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::row_pen_edge_off);
    return on;
}

bool ForwardOffRed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::row_pen_forward_off);
    return on;
}

bool NotNowRed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::row_pen_not_now);
    return on;
}

bool FlushOffRed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::join_seed_flush_off);
    return on;
}

bool OwedOffRed() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::join_seed_owed_off);
    return on;
}

}  // namespace coop::dev::row_pen_hold
