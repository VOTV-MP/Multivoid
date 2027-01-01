// coop/dev/story_drill_internal.h -- [dev] what the parts of coop/dev/story_drill share. Src-local.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <sstream>
#include <string>

namespace coop::dev::story_drill {

inline constexpr int kBound = 90;  // seconds a wait on an event may take before the run is INVALID
inline constexpr int kGuest = 1;   // the guest's slot

void* Me();  // this machine's own player, or null. Game thread

// A new actor of `cls`, loaded from `path` when this world has not loaded it. Game thread.
void* SpawnAt(const wchar_t* cls, const wchar_t* path, const ue_wrap::FVector& at);
void End(void* actor);  // destroys it when it is still live

int Events();  // this machine's count of running events, or -1. Game thread

// HOST: waits for the element of `actor`, or, held, for the birth catch to have run; false with INVALID said.
bool Born(void* actor, bool held, uint32_t& eid);

// GUEST: this machine's instances of exactly `cls`, game thread; and, of element `eid`, whether it holds a copy of that
// class (with eid 0, how many it holds).
int Instances(const wchar_t* cls);
int Copies(const wchar_t* cls, uint32_t eid);
// GUEST: a copy still waiting on its class load is waited for. False when the wait never ended. Worker thread.
bool Landed(uint32_t eid);

// HOST: sends `command` behind all the host has sent, and reads the guest's answer.
bool Tell(const std::string& command, std::string& answer);

// The arm `world` has two parts, each with its own legs; the guest comes again once, prepared and checked by both.

namespace events {  // what a story event plays and shows
bool SetUp();  // HOST, game thread: its watch; the church as it is, no salt pile yet. False when either is not so
std::string Command(const std::string& verb, std::istringstream& in);  // GUEST: empty when the verb is not this part's
bool Legs();         // HOST: its legs, and the guest's own strike
bool PrepareJoin();  // HOST: a salt pile, a cutout up, the church angry
bool CheckJoin();    // HOST: what the guest that came again has of them
void PutBack();      // HOST
}  // namespace events

namespace ship {  // the Ariral ship, its flyby and the Antibreather's cave
void Register();  // both peers, at the thread's start. Game thread
bool SetUp();     // HOST, game thread: the ship down, the players far from the cave; the clock set to 01:00
std::string Command(const std::string& verb, std::istringstream& in);  // GUEST: empty when the verb is not this part's
bool Legs();         // HOST
bool PrepareJoin();  // HOST: the cave open, the ship still up
bool CheckJoin();    // HOST: what the guest that came again has of them
void PutBack();      // HOST
}  // namespace ship

namespace halloween {  // the arm `halloween`, whole
void Register();  // both peers, at the thread's start. Game thread
bool GuestReady();  // on the guest: its player stands, its join is done and its counters are in. Game thread
std::string Command(const std::string& verb, std::istringstream& in);
void Lead();
}  // namespace halloween

// HOST: the guest leaves and comes again; false with the verdict said.
bool RejoinGuest();

}  // namespace coop::dev::story_drill
