// coop/dev/host_keep_things.h -- [dev] the host-keeps drill's arm `things`: what the host made must reach a client that
// rejoins alone, and the host's removals of it must reach that client too. Each thing is made on the route its lane records
// as the host's own: two anchored hooks (the adopted table), the night eyes made with a client there and a second pair made
// with the host alone (the owner-entity list), a plain wisp far from every player at night (the NPC table), a pinecone (the
// spawn death-watch), a found dingus (the found set) and a whiteboard the host has a pen down on (the device claims). The
// second hook ends while the rejoiner loads. Run as the config row host_keep_drill says; the judge is the rejoined client,
// and a time bound says INVALID only. Game thread.

#pragma once

#include <string>

namespace coop::net { class Session; }

namespace coop::dev::host_keep_things {

// Every pump tick while the arm is `things`, on either role. `life` is 2 on the rejoined client, `arm` names the arm and
// its red switches for the lines.
void Tick(coop::net::Session& session, int life, const std::string& arm);

// HOST: the last client left, before the teardown that follows.
void NoteHostAlone();

// HOST: a joiner's save was just cut.
void NoteCaptured();

}  // namespace coop::dev::host_keep_things
