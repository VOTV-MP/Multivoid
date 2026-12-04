// coop/dev/hostile_drill_explosion_detail.h -- what the explosion family's files share: the arm table, the verdict
// print and the lobby-chat lines the two peers say to each other. Private to coop/dev: hostile_drill_explosion*.cpp,
// and the explosion drill's witch car arm, which reads the chat helpers.

#pragma once

#include "coop/dev/hostile_drill_explosion.h"

#include "coop/world/explosion_request.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace coop::dev::hostile_drill::explosion::detail {

using Clock = std::chrono::steady_clock;
constexpr auto kFailBound = std::chrono::seconds(180);   // a failure bound, never a wait
constexpr uint8_t kSlot = 1;                             // the one slot the family acts on

// What the client holds in its hand for the arm.
enum class Hand : uint8_t { Empty, Rpg, Sticky, Grenade };
// Plain: one run of messages. The others carry a mechanism of their own; Paced sends its reports at the row's own refill, so
// the rate bucket refuses none.
enum class Mode : uint8_t { Plain, Story, NotReady, Flood, Evicted, Rejoin, Paced };

// A refusal reason of the shots lane (coop/shots/shot_counters.h, matched by its text) and how many are wanted.
struct ShotWant {
    const char* why;
    uint32_t    n;
};

// One arm: the messages the client sends (`sent`, the accounting total: a ShotReport or an ExplosionRequest each), and
// the host's expected deltas. Every counter not named here must stay at 0. Flood and Evicted expect their own shapes:
// the rows' rate bucket refuses the reports past its burst, so how many are judged is not fixed (see Mismatch).
struct Spec {
    const char*                       name;
    Arm                               arm;
    Hand                              hand;
    Mode                              mode;
    uint32_t                          sent;
    uint32_t                          judged;        // reports the shots judge passed
    uint32_t                          requests[3];   // requests accepted: projectile, hand, self
    ShotWant                          shotWants[3];  // the shots lane's refusals, by reason; a null `why` ends the list
    coop::explosion_request::Refusal  refusal;       // the one explosion-lane reason expected, Count for none
    uint32_t                          refused;
    bool                              hostPlayer;    // the host's own player is guarded too (a blast lands at its puppet)
};
const Spec* SpecOf(Arm a);

// The verdict line: PASS to the info log, FAIL and INCONCLUSIVE as warnings.
void Verdict(Arm a, const char* what, const std::string& why);

// The lobby chat lines: the host's ready line for a life of the client (1, and 2 for the rejoin arm's returning
// occupant), and the rejoin arm's shot-taken line.
std::string ReadyLine(Arm a, int life);
std::string TakenLine(Arm a);
void Say(const std::string& line);
// True when a LIVE chat row holds `needle`. A row seeded at the join sits in the retained tier and never counts, so a
// peer acts on what the other said after it joined, never on the record of an earlier life.
bool ChatHasLive(const std::string& needle);
// A feed walk is a few times a second: true on every fifteenth call.
bool PollDue();

// The class name of what `h` puts in a hand (the wchar form the hand lane compares).
const wchar_t* HandClass(Hand h);

void ClientTick(coop::net::Session* s, const Spec& sp);
void ClientReset();
void HostTick(coop::net::Session* s, const Spec& sp);
void HostReset();

}  // namespace coop::dev::hostile_drill::explosion::detail
