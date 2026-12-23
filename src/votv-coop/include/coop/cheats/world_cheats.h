// coop/cheats/world_cheats.h -- whether cheats are on in the running game: the answer of the row net.cheats. It is off by
// default, for everyone and with or without a session. Every door a cheat goes through asks On() before it asks who the
// player is or what role he has.
//
// Who is asked: the host and a solo player by their own row; a client by the host's value alone, so before that value
// arrives he is off, and his own ini never answers. It is off in the main menu, and for a client whose session ended
// while its world still stands.

#pragma once

#include <cstdint>
#include <string>

namespace coop::cheats::world_cheats {

// Follow the row, the session, the running world, a client's finished join and its own cheats right, and tell that
// client of the last two. `cheatMenuKeyName` reads the name of the cheat menu's key, which the word about the right says,
// and answers "" when a press of the key does not open the menu: the word then names no key. Once, at boot, before any
// session and with no session too.
void Install(std::string (*cheatMenuKeyName)());

// Whether cheats are on now. Any thread.
bool On();

// On(), and this install's developer keys are on. The developer readouts draw and toggle only then. Any thread.
bool Developer();

// A function told, on the game thread, each time On() changes, with what it is now: a surface that stands open because
// cheats were on closes on false, and a list whose lines stand only with cheats repaints on either. Install time, the boot
// thread.
using ChangeFn = void (*)(bool on);
void AddChangeListener(ChangeFn fn);

// The one log line of an act refused because cheats are off. `what` names the act.
void Refuse(const char* what);

// How many times Refuse was called: a drill reads it around an act to see that the act asked the switch. Any thread.
uint32_t Refusals();

// Whether a server-setting line about net.cheats is said here. A guest whose join has not yet been told the state
// reads that one line instead. Game thread.
bool SayChangeLine();

}  // namespace coop::cheats::world_cheats
