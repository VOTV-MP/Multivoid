// coop/world/story_trigger_sync.h -- the blood skeleton, the steppers and the Rozital ship run for every player.
//
// Three level objects each wait for one call. The desk's save of a certain signal runs trigger_bloodSkeleton_C (its blood
// is left on the floor), a level box runs a stepper_C (footsteps walk its path), and a refiner's completion runs the
// Rozital ship (roz_anim_C), which attacks and vanishes when a player comes into its sphere. The host runs the desk and
// the refiner for everyone, so a client saw none of it, and a client's own box ran a stepper no other player heard.
//   HOST   -- each run is sent to every client (EventCue 200 to 203, at the object's place, a stepper's at its walk's
//             first point). Its boxes and the ship's sphere see a client's puppet as they see its own player. A joiner is
//             sent what stands: the blood, the ship's wind-up, its attack and its end. A stepper's walk under way is not
//             sent to it.
//   CLIENT -- its own run is refused; on the cue it runs its own object, unless the blood stands or the ship is gone here.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::story_trigger_sync {

// The EventCue ids; the cue registry's ids are append-only.
inline constexpr uint32_t kCueBloodSkeleton = 200;
inline constexpr uint32_t kCueStepper       = 201;
inline constexpr uint32_t kCueRozShip       = 202;   // its trigger ran: the wind-up
inline constexpr uint32_t kCueRozAttack     = 203;   // a player came into its sphere

void Install(coop::net::Session* session);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// HOST: what stands, to a joiner at its world-ready (coop/session/connect_replay).
void SendJoin(int slot);

// CLIENT: the ship's attack cues run here this session, for a drill that judges that the run began.
uint32_t AttacksRunHere();

void OnDisconnect();

}  // namespace coop::story_trigger_sync
