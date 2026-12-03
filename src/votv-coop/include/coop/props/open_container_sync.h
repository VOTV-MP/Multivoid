// coop/props/open_container_sync.h -- what an open container holds is the host's.
// Gameplay/network layer (principle 7); the engine is reached through ue_wrap.
//
// An open container (prop_openContainer_C: a bowl, a plate, a fridge shelf, a basket, a waste basket) glues what lies in it
// to itself while it stands upright (its `itemsInside`, each attached and frozen) and lets go when one wakes. On the host
// the glued props then ride the container; on a client the copies never glued (a mirror's overlap is not the host's), so
// a moved bowl left its contents behind there. HOST: each container's glued props, by element id, go to every peer on a
// change and to a joiner (OpenContainerState). CLIENT: each named copy is attached to its container's copy where it stands,
// and one the host let go is detached. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct OpenContainerStatePayload;
}  // namespace coop::net

namespace coop::open_container_sync {

// Cache the session. Idempotent.
void Install(coop::net::Session* session);

// HOST: poll the containers twice a second and send a change. CLIENT: apply the states it holds (an item bound late
// is attached when it binds). Game thread.
void Tick(coop::net::Session& session);

// CLIENT: a container's glued props.
void OnState(const coop::net::OpenContainerStatePayload& p);

// HOST: every container that holds something, to a joiner at its world-ready.
void SendJoin(int slot);

// The session ended: everything is forgotten.
void OnDisconnect();

}  // namespace coop::open_container_sync
