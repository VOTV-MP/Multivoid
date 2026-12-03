// coop/props/save_key.h -- an actor_save keyed actor's save key (Aactor_save_C::Key) as the lanes name it.
// A wire or a weld (wire_C, weld_C) is no prop, so no prop lane names it; its save key does, the same on every peer once
// the host has given it one and told the others. Game thread.

#pragma once

#include <string>

namespace coop::save_key {

// `actor`'s key, or empty for none (an unkeyed actor, or one keyed None).
std::string KeyOf(void* actor);

// `actor`'s key, given one when it has none: the game's own GetKey (lib_C::assignKey) hands one back without keeping
// it, so it is set here, and one of ours (`prefix`_<tick>_<n>) when even that is none.
std::string AssignKey(void* actor, const char* prefix);

// Set `actor`'s key (its own setKey).
void SetKey(void* actor, const char* key);

}  // namespace coop::save_key
