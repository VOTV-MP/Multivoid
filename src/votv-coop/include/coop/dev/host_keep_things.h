// coop/dev/host_keep_things.h -- [dev] the host-keeps drill's arm `things`: what the host made while a client watched must
// reach a client that rejoins alone, and the host's later removals of it must reach that client too. Five things, each made
// on the route its lane records as the host's own: an anchored hook (the adopted table), the night eyes (the owner-entity
// list), a plain wisp (the NPC table), a pinecone (the spawn death-watch) and a found dingus (the found set). Run as the
// config row host_keep_drill says; the judge is the rejoined client, and a time bound says INVALID only. Game thread.

#pragma once

#include <string>

namespace coop::net { class Session; }

namespace coop::dev::host_keep_things {

// Every pump tick while the arm is `things`, on either role. `life` is 2 on the rejoined client, `arm` names the arm and
// its red switches for the lines.
void Tick(coop::net::Session& session, int life, const std::string& arm);

// HOST: the last client left, before the teardown that follows.
void NoteHostAlone();

}  // namespace coop::dev::host_keep_things
