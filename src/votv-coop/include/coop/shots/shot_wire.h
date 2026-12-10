// coop/shots/shot_wire.h -- where a shot's four messages land once the receive boundary (coop/dispatch/event_dispatch_shots.cpp) has
// passed them: ShotReport and ShotHit on the host, from a client; ShotCue on a client, from the host; and ShotEffect on a client, from
// the host, the look of an effect it made. It counts what it is given and what the boundary refused; a report or a hit goes on to the
// host's judge (coop/shots/shot_judge.h), and a cue goes on to the show (coop/shots/shot_show.h), whose own tests a refused cue is
// counted under. Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
struct ShotReportPayload;
struct ShotHitPayload;
struct ShotCuePayload;
struct ShotEffectPayload;
}  // namespace coop::net

namespace coop::shots {

// A direction on the wire is a unit vector within these lengths: the receive boundary passes only those, and the judge
// widens a trace's length by the larger, since a direction that long is a legal one.
inline constexpr float kDirMinLen = 0.98f;
inline constexpr float kDirMaxLen = 1.02f;

// HOST: a client's shot. `slot` is the sender's connection slot, at least 1; the payload passed the boundary.
void OnReport(int slot, const coop::net::ShotReportPayload& p);

// HOST: more hits of a client's shot.
void OnHit(int slot, const coop::net::ShotHitPayload& p);

// CLIENT: the host's cue for a judged shot, shown.
void OnCue(const coop::net::ShotCuePayload& p);

// CLIENT: the host's look of an effect it made on a prop (coop/shots/shot_effect.h), added to this peer's copy of the prop.
void OnEffect(const coop::net::ShotEffectPayload& p);

// One refusal at the receive boundary: the sender's slot (0xFF for an unknown one) and the reason, a static string.
void NoteRefused(uint8_t slot, const char* why);

// Close the refusal window once its span is past. Cheap when none is open; every tick.
void FlushRefusals();

// Say what the session received and refused, then forget it.
void ResetWire();

}  // namespace coop::shots
