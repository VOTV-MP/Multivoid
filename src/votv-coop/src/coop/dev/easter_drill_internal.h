// coop/dev/easter_drill_internal.h -- [dev] what the parts of coop/dev/easter_drill share. Src-local.

#pragma once

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::easter_drill {

inline constexpr int kBound = 90;  // seconds a wait on an event may take before the run is INVALID
inline constexpr int kGuest = 1;   // the guest's slot

void* Me();  // this machine's own player, or null. Game thread
std::vector<void*> LiveOf(const wchar_t* cls);  // every live instance of exactly `cls`, one born now included. Game thread
uint32_t Achievements();  // the Easter achievement's calls this machine's gate has cancelled
uint32_t ZoneRuns();      // the runs of this machine's zone animation
void* CopyOf(uint32_t eid);  // GUEST: this machine's copy of the bunny of element `eid`, or null. Game thread

// HOST: sends `command` behind all the host has sent and waits for `ok`; false with the verdict said.
bool Tell(const std::string& command);

// HOST: the drill's current ominous bunny, or null. Game thread
void* Bunny();
void SetBunny(void* actor);

// HOST, game thread: `actor` put 3 m from the guest on the side away from the host (`byGuest`), or 3 m from the host on
// the side away from the guest, facing outward. False when a player cannot be read or the move does not run.
bool PlaceNear(void* actor, bool byGuest);

// HOST: a new bunny beside the guest, made the current one, its element in `eid` and the guest's copy of it seen. False
// with the verdict said.
bool NewBunny(uint32_t& eid);

void PutAway(void* bunny);  // HOST, game thread: its eggs marked in, so that it bears nothing, then destroyed

namespace talk {  // the rocket, the talk, the eggs and the goodbye
std::string Command(const std::string& verb, std::istringstream& in);  // GUEST: empty when the verb is not this part's
bool Legs();  // HOST
}  // namespace talk

namespace angry {  // the zap, the angry bunny, its lasers and the guest that comes again
void Register();  // both peers, at the thread's start. Game thread
std::string Command(const std::string& verb, std::istringstream& in);  // GUEST
bool Legs();      // HOST: the zap, the angry bunny and its lasers, then the guest that comes again
}  // namespace angry

}  // namespace coop::dev::easter_drill
