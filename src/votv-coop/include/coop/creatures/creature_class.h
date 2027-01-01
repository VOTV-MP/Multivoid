// coop/creatures/creature_class.h -- what a creature is: a class on the NPC allowlist
// (ue_wrap/core/sdk_profile_names.h, kNpcAllowlist) or a child of one, told by its name along the
// class chain, so it is told whenever the game loads the class.

#pragma once

namespace coop::creature_class {

// Makes the allowlist's class names into engine FNames, once; IsCreature answers false before it
// has. Game thread.
void MakeNames();

// The trust-boundary check both sides use: true iff `cls` or an ancestor carries one of the
// allowlisted class names. False until MakeNames has run. Any thread.
bool IsCreature(void* cls);

// Is `actor` a Rufus or a child of it? By the name along the class chain; false until MakeNames has run. Any thread.
bool IsRufus(void* actor);

}  // namespace coop::creature_class
