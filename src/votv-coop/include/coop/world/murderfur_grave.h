// coop/world/murderfur_grave.h -- the murder kerfur's grave (murderKerfuroDig_C): its step, and what a copy of it may do.
//
// The grave is the host's. The fixture lane (coop/world/ambient_fixture_sync) carries its place, its step and its end.
// The grave's two functions are watched here: a client's copy does nothing by itself, so its own dig timer
// (attemptDigout) is cancelled, and a dig on it (digOut) is cancelled and asked of the host through the scoop lane
// (coop/props/scoop), except inside Apply, which runs the game's own digOut for the host's step. On the host both run,
// and the fixture lane is told of a dig. The copy's two births at its end are refused by coop/world/shared_births. The
// two lanes register what the watches call, so this module includes neither. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::murderfur_grave {

// What the fixture lane answers: `dug`, a grave of the host's was dug; `numberOf`, the host's number of a client's copy,
// 0 for a grave the host has not named.
void SetFixtureLane(void (*dug)(), uint32_t (*numberOf)(void* grave));
// The scoop lane's ask: a client's dig on the copy of grave `number`, which stands at `place`.
void SetDigAsk(void (*ask)(uint32_t number, const ue_wrap::FVector& place));

// The session, and the two watches, registered once.
void Install(coop::net::Session* session);
void OnDisconnect();

// HOST: the step a grave is sent with: its own, held to what the wire carries.
uint8_t WireStep(void* grave);
// HOST: the step its kerfur comes out at is reached; one more dig would bear a second.
bool Finished(void* grave);

// CLIENT: the host's step on the copy it numbered `number`. The first one a copy is told writes the step and starts its
// climb, silently; a later one runs the game's own digOut, so two digs that came as one sound once and climb the whole way.
void Apply(void* grave, uint32_t number, uint8_t step, bool first);

// [dev] The digOut runs Apply has made since the process began.
uint32_t RunsInScope();

}  // namespace coop::murderfur_grave
