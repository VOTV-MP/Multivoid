// coop/dev/row_pen_hold.cpp -- see coop/dev/row_pen_hold.h.

#include "coop/dev/row_pen_hold.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/log.h"

namespace coop::dev::row_pen_hold {

namespace {

bool g_signals = false;
bool g_mails = false;

bool& Flag(Lane lane) { return lane == Lane::Signals ? g_signals : g_mails; }

}  // namespace

void Set(Lane lane, bool held) {
    if (Flag(lane) == held) return;
    Flag(lane) = held;
    const char* const name = lane == Lane::Signals ? "signals" : "mails";
    if (held) UE_LOGI("[ASK-STUCK] HELD: the %s lane takes no incoming row here", name);
    else UE_LOGI("[ASK-STUCK] HELD: the %s lane let go", name);
}

bool Holds(Lane lane) { return Flag(lane); }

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

}  // namespace coop::dev::row_pen_hold
