// coop/props/module_hand.h -- which desk modules a client moved last, as the host knows it. The host asks where
// its own copy of a module touches a slot of a desk that is on (coop/interactables/physmods_sync). A set of
// modules with no slot in it: nobody asks which client. Only the host writes and asks it; Clear runs on every
// peer. Game thread. An actor that is no module is left out.

#pragma once

namespace coop::module_hand {

// A client moved `actor`: its hold started here, its hook tied it, the host took its drop or throw, or the host
// made it the client's to sync.
void NoteClient(void* actor);

// The host's own player took `actor` up.
void NoteHost(void* actor);

bool ClientMovedLast(void* actor);

// The last client left, or the session ended.
void Clear();

}  // namespace coop::module_hand
