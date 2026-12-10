// coop/world/holiday_sync.h -- the world's holidays are the host's.
//
// The game decides its holidays once per level load, from the machine's own date: mainGamemode_C::setJolly writes isHalloween,
// isChristmas, isEaster and april1st (and the ATV writes an april1st of its own at its begin play). A joiner whose clock says
// another day would load the host's save into another holiday: a witch broom that ends itself, a tree that is not there, a
// winter that is not. The carrier is one replicated server row, world.holidays (config_registry_rows.inc): `auto`, `none` or a
// comma-separated set of halloween, christmas, easter and april1st. The row model is the whole transport: the host's snapshot
// reaches a client before its world loads (coop/session/server_settings_sync), and a client reads it where it is needed.
//
// HOST. Its world loaded before its session began, with the script gate not yet held, so nothing watches the host's setJolly:
// what the host's world decided at its own load keeps the date-based flags, as single player decides once per load too. At the
// session's first tick (HostTick, after the session layer is filled and before any snapshot), the row `auto` is resolved from the four flags the
// host's gamemode holds and put into the session layer as the set, so the wire carries only a set; an explicit row (ini,
// environment) is written into the host's gamemode. A `/set world.holidays <set>` mid-session writes the host's gamemode at once, and `auto`
// is resolved again from the date (the game's own setJolly runs), so no client is sent `auto`; decorations spawned once at a load stay.

#pragma once

#include "ue_wrap/world/game_mode.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net { class Session; }

namespace coop::holiday_sync {

enum class Parsed : uint8_t { Set, Auto, Unknown };

// The row's text as a set: `none` is the empty set, a comma-separated list of the four names (any case, spaces round a name
// allowed) a set, `auto` is Auto, and anything else, an empty text and an unknown or empty name included, is Unknown with
// `out` unchanged.
Parsed ParseText(std::string_view text, ue_wrap::game_mode::Holidays& out);

// A set as the row's text: `none`, or the names in the fixed order halloween, christmas, easter, april1st, comma-separated.
std::string FormatSet(const ue_wrap::game_mode::Holidays& h);

// CLIENT. A watch on setJolly (PRE) cancels the body and writes the held set, so every reader after it in the load's chain, and
// every actor loaded after it, sees the host's flags no later than single player does. A watch on the ATV's begin play (POST)
// writes the ATV's own april1st from the set. A row that arrives as `auto`, or does not parse, is a defect, said once: the
// client's own body then runs. The held set is the session layer itself, so it ends with the session. Idempotent; safe every tick.
// MTA bundles a joiner's world state into one packet (CMapInfoPacket.cpp:92-171); this is that shape on the row snapshot.
// Game thread.
void Install(coop::net::Session* session);

// The host's pump tick, ahead of the settings snapshot: once per session, follow the row and resolve it into the host's world.
// A client's tick does nothing. Game thread.
void HostTick(coop::net::Session& session);

}  // namespace coop::holiday_sync
