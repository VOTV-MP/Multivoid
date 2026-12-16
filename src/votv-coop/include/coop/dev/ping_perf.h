// coop/dev/ping_perf.h -- the ping's frame cost measured under load (ping_perf=1 on every peer, with perf_probe=1).
// Dev layer: drives coop::ping through its drill entry; it changes no shipped path.
//
// HOST: once slot 2's world is ready, waits 100 s (the idle half), says the word active, and 100 s later the
// word stop (drill chat, tagged [PING-PERF]). EVERY PEER between the two words pings a point 3 m before its
// player as often as the cooldown lets, so each screen draws every player's live ping. The perf probe's 1 Hz
// lines (its ping and pingDraw buckets among them) are read per half after the run. Game thread.

#pragma once

namespace coop::net {
class Session;
}

namespace coop::dev::ping_perf {

void Tick(coop::net::Session* s);

}  // namespace coop::dev::ping_perf
