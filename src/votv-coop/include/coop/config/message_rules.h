// coop/config/message_rules.h -- which of the host's rules stands over which of a player's Messages rows: a kind of message the
// host turned off is silenced whatever the player chose. One list, read by the hint feed's wiring (harness/hint_feed_wiring) and
// by the Settings page, where the player's row closes under such a rule. Any thread.

#pragma once

#include "coop/config/config_registry.h"

namespace coop::config {

// The host's rule that stands over a player's Messages row; null for a row that no rule of the host silences.
const config_registry::FlagRow* HostRowOf(const config_registry::EnumRow& player);
// The same for a row known only as a registry row, as the Settings page holds it.
const config_registry::FlagRow* HostRowOf(const config_registry::Row* player);

// Whether `row` is a rule of the host that stands over some player's row.
bool IsMessageRule(const config_registry::Row* row);

}  // namespace coop::config
