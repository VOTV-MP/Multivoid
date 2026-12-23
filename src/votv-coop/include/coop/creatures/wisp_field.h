// coop/creatures/wisp_field.h -- the blue wisp's contact is a field, not a touch: its sphere lets whatever is inside
// fall out of gravity and gives it back on leaving (wisp_blu_C's two overlap stubs). Each machine lifts its own
// player by its own copy of the wisp, mirrored with its brain off but for these two stubs' entries: a client's copy
// acts on this machine's own body alone (things are the host's, the other players their machines'), and the host's
// wisp never on a puppet's. No packet carries "inside" better than the place both see, and a body's own physics
// already runs on its owner's machine here. MTA sets a ped's gravity on the server and the ped's owner applies it
// (reference/mtasa-blue/Client/mods/deathmatch/logic/rpc/CPedRPCs.cpp:122-143); ours is each machine's own copy,
// since the field is continuous and follows the streamed wisp. A copy that ends around the body gives the gravity
// back. Coop layer; game thread.

#pragma once

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::wisp_field {

// Register the two watches and the end of a copy, each once per process, and keep the session, whose role says
// whose bodies the field may take. Called every pump tick by the install fanout.
void Install(coop::net::Session* session);

// Teardown: give back what a copy still holds, and drop the records.
void OnDisconnect();

}  // namespace coop::wisp_field
