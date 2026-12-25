// coop/props/named_child.h -- the base computer's five loose parts as props of the session.
//
// The case, keyboard, mouse, speaker and ZIP slot are prop_C child actors of the world's one laptop, and the prop
// lanes leave child actors out: a child's Key is minted per machine, so it names nothing on another. These five have a
// parent that is the same object everywhere, so each machine computes the same name for each and writes it as the
// part's Key, under a prefix of our own. A part that carries such a Key is a prop like any other; every other child
// stays excluded. MTA precedent: a vehicle's door is named by its parent element and an index
// (CStaticFunctionDefinitions.cpp:7847); ours are free bodies a player carries off, so each is an element of its own.

#pragma once

#include <string>

namespace coop::named_child {

// [dev] The pc_parts_red row names `arm`: a red arm of the drill of these parts. Resolved once.
bool Red(const char* arm);

// `key` is one this module mints. Any thread.
bool IsNamedKey(const std::wstring& key);

// `actor` is a child actor the prop lanes leave out: any child actor but one that carries a key of ours. Raw reads,
// any thread.
bool Excluded(void* actor);

// HOST: names the five parts and hands each named one to `enrol`, which makes it a prop element: the element tracker asks
// this module which keys are ours, so the enrolling is the caller's. Idempotent. Game thread.
void NameForSession(void (*enrol)(void* part));

// CLIENT: names the five parts, so that the host's row for one finds it by its key, and hands each to `track`
// (coop/props/join_membership_sweep, the one caller). Idempotent. Game thread.
void NameLocal(void (*track)(void* part));

// Hands `each` the parts this machine has named that still live; none before a naming. No walk. Game thread.
void ForEachNamed(void (*each)(void* part));

}  // namespace coop::named_child
