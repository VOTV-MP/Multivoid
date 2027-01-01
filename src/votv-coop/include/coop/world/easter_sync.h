// coop/world/easter_sync.h -- the Easter event is one event, the host's: the zone's rocket, the ominous bunny and its eggs.
//
// Seven carrots in the old well start the zone's animation (easterZone_C), which ends in an ominousBunny_C. When its talk
// ends it lays its eggs at the map's egg places and throws two gifts; it takes the eggs back one by one, and after the last
// it says goodbye and goes in a harmless blast. An eaten egg hides it and brings the angry bunny (bunnySpawner_C).
// Every machine ran all of it for itself, so a client's talk, eggs and gifts were nothing to the others.
//   HOST: its bunny is a world actor (coop/world/world_actor_sync), its eggs and gifts are its props. Each step it takes
//   is told to every client (kCueEaster, x = Step, y = the bunny's element id), and a joiner is told where the bunny
//   stands. The angry bunny flies at the nearest player (coop/creatures/served_player).
//   CLIENT: it bears no bunny of its own, a save's included (coop/world/shared_births), and its zone and bunny lay nothing
//   (coop/world/spawn_authority). A talk that ended here, and an egg given here, are cancelled and asked of the host
//   (coop/props/prop_act_easter). At the host's step its copy runs the game's own body for it, so its talks change as the
//   host's do; the reply to an egg is spoken to a player near it.
// Game thread.

#pragma once

#include <cstdint>

namespace coop::net {
class Session;
struct EventCuePayload;
}  // namespace coop::net

namespace coop::easter_sync {

inline constexpr uint32_t kCueEaster = 180;  // x = Step, y = the bunny's element id (0 for the rocket)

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

// Every pump tick: the watches once, and the steps a copy waited for shown. A loaded save's bunny is enrolled by
// coop/world/event_show_sync's walk of the standing event actors.
void Install(coop::net::Session* session);

// Whether this machine's player stands near enough to `bunny` to be spoken to.
bool HeardHere(void* bunny);

// HOST: while one lives, no talk of `bunny`'s starts on this machine unless its player is near enough to hear it. A talk
// that ran here and was stopped would count as heard out, and the last of them would end the bunny. Its hint still
// stands, so a player who walks up hears it from its first line. Game thread.
class Unheard {
public:
    explicit Unheard(void* bunny);
    ~Unheard();
    Unheard(const Unheard&) = delete;
    Unheard& operator=(const Unheard&) = delete;
};

// HOST: a joiner's world is ready, behind the world actors' snapshot: the bunny's stage is told to it, and each standing
// angry bunny is served again.
void QueueConnectBroadcastForSlot(int slot);

// A client's receiver: true when the cue was this lane's.
bool OnCue(const coop::net::EventCuePayload& p);

// Right before the world actors' copies are destroyed on leaving: a copy of the bunny that goes with eggs still out would
// bear an angry bunny of this machine's own, so each copy is marked as one that has them all. Asks no role: the session no
// longer runs by then.
void OnMirrorsEnding();

void OnDisconnect();

// [dev] A drill's hold on one step: while held the host tells nobody of it. Cleared at a session's end. Game thread.
void DevHold(Step s, bool held);

// [dev] While on, HeardHere answers false: this machine's player counts as far from every bunny. Cleared at a session's
// end. Game thread.
void DevFar(bool on);

}  // namespace coop::easter_sync
