// coop/props/saw_cut_host.h -- a client's cut, made by the host in one step on its own prop.
//
// The tick of prop_hacksaw that completes a cut spawns the scraps of the row the prop's surface names at random points of
// the prop's box, calls the prop's `broken`, destroys it and ends the saw's cut. On a client's machine a container's spill
// would be born there alone while the destroy took the host's prop, and two saws would each end their own copy of one
// thing. So the client's tick stays cancelled (coop/props/hacksaw_cut) and the host does the whole of it here, reading the
// scrap row and the count from its own copy as the Blueprint does. MTA has the server make the product of a judged request
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:3338-3367).

#pragma once

#include <cstdint>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::props::saw_cut_host {

// HOST: make the cut of `prop` (keyed `key`) that `slot`'s saw completed. Zero when it is made: the scraps born and the
// prop ended for every peer. Otherwise the kContainerBreak* reason it is not made, with nothing changed. A prop someone
// else holds is not cut, nor is one the game's own saw refuses to start on, read from the host's copy: static or frozen,
// not heavy, a surface it does not saw, or a class that answers isNotSawable. Game thread.
uint8_t Cut(coop::net::Session& session, int slot, void* prop, const std::wstring& key);

}  // namespace coop::props::saw_cut_host
