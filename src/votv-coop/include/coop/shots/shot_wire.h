// coop/shots/shot_wire.h -- where a shot's three messages land once the receive boundary
// (coop/dispatch/event_dispatch_shots.cpp) has passed them: ShotReport and ShotHit on the host, from a client, and ShotCue on
// a client, from the host. This stage only counts what it is given and what the boundary refused; no judge, queue or show
// copy sits behind it. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct ShotReportPayload;
struct ShotHitPayload;
struct ShotCuePayload;
}  // namespace coop::net

namespace coop::shots {

// HOST: a client's shot. `slot` is the sender's connection slot, at least 1; the payload passed the boundary.
void OnReport(int slot, const coop::net::ShotReportPayload& p);

// HOST: more hits of a client's shot.
void OnHit(int slot, const coop::net::ShotHitPayload& p);

// CLIENT: the host's cue for a judged shot.
void OnCue(const coop::net::ShotCuePayload& p);

// One refusal at the receive boundary: the sender's slot (0xFF for an unknown one) and the reason, a static string.
void NoteRefused(uint8_t slot, const char* why);

// Close the refusal window once its span is past. Cheap when none is open; every tick.
void FlushRefusals();

// Say what the session received and refused, then forget it.
void ResetWire();

}  // namespace coop::shots
