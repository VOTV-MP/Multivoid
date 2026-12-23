// coop/dev/show_census.h -- [dev] a census of what creatures show (row show_census = off | log | drill). On the host it
// takes the creature shows' scope marks (coop/creatures/npc_mirror_brain) and reads the sound, particle, montage and
// component natives before they run, and says each creature show at its 1st, 2nd, 4th ... time: the asset and whether
// the class's list carries it, the graph entry and whether the copy plays it. It changes nothing the game does. `drill`
// also drives two games: creatures raised one after another, then a base with its lights, radios and rain on.
// Coop layer, dev only.

#pragma once

#include <windows.h>

#include <cstdint>

namespace coop::net {
class Session;
}

namespace coop::dev::show_census {

void OnBoot();                                // the frame timing the drill reads, when the row is on
void Install(coop::net::Session* session);    // the hooks on the host; asked every pump tick until they are in
void Tick(coop::net::Session* session);       // the drill's keep-alive of this machine's player
void OnDisconnect();                          // the closing table, when the drill has not printed it

// The drill's thread (show_census_drill.cpp).
DWORD WINAPI Thread(LPVOID);

// What the drill asks of the census. All on the game thread.
struct Totals {
    uint32_t shows;
    uint32_t creatures;  // creatures that showed at least once
    uint32_t outside;    // shows made outside any graph run of their creature
};
Totals Read();
uint32_t ShowsOf(void* creature);
void SetHooksArmed(bool armed);
void SetProbing(bool probing);  // the drill's own component calls are not shows
void PrintClosing(const char* why);

}  // namespace coop::dev::show_census
