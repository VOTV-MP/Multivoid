// coop/world/easter_sync.h -- the Easter event is one event, the host's: the zone's rocket, the ominous bunny and its eggs.
//
// Seven carrots in the old well start the zone's animation (easterZone_C), which ends in an ominousBunny_C. When its talk
// ends it lays its eggs at the map's egg places and throws two gifts; it takes the eggs back one by one, and after the last
// it says goodbye and goes in a harmless blast. An eaten egg hides it and brings the angry bunny (bunnySpawner_C).
// Every machine ran all of it for itself, so a client's talk, eggs and gifts were nothing to the others.
//   HOST: its bunny is a world actor (coop/world/world_actor_sync), its eggs and gifts are its props. Each step it takes
//   is told to every client (kCueEaster, x = Step), and a joiner is told where the bunny stands.
//   CLIENT: its own bunny ends as it is made, and its zone and bunny lay nothing (coop/world/spawn_authority). A talk that
//   ended here, and an egg given here, are cancelled and asked of the host (EasterAsk). At the host's step its copy runs
//   the game's own body for it, so its talks change as the host's do; the reply to an egg is spoken to a player near it.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
struct EasterAskPayload;
}  // namespace coop::net

namespace coop::easter_sync {

inline constexpr uint32_t kCueEaster = 180;  // x = Step

enum class Step : uint8_t {
    Rocket = 1,  // the zone's animation started
    TalkEnded,   // the first talk ended: the eggs are out
    Repeated,    // the bunny was asked again: more gifts
    EggTaken,    // it took an egg and wants more
    EggKnown,    // it was given an egg it already has
    AllIn,       // it took the last egg
    Goodbye,     // its last talk ended: the achievement, and it goes
    Hidden,      // an eaten egg's spawner hid it
    Waiting,     // to a joiner: the first talk has ended before it came
    Count
};
enum class Act : uint8_t { TalkEnded = 1, Repeated, Give, Goodbye, Count };

// Every pump tick: the watches once, and after a bunny's begin play the host's enrolled or a client's own ended.
void Install(coop::net::Session* session);

// HOST: a client's talk end or egg, its sender slot and length checked by the dispatcher.
void OnAsk(coop::net::Session& session, const coop::net::EasterAskPayload& p, uint8_t slot);

// HOST: the bunny's stage to a joiner, behind the world actors' snapshot.
void QueueConnectBroadcastForSlot(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

void OnDisconnect();

}  // namespace coop::easter_sync
