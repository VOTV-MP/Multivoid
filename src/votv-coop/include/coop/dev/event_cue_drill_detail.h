// coop/dev/event_cue_drill_detail.h -- what the event cue drill's frame (event_cue_drill.cpp) and its arms
// (event_cue_drill_arms.cpp) share: the arm names, what the host expects, and the arm functions the frame calls.
#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::dev::event_cue_drill::detail {

enum class Arm : uint8_t {
    Off, HostEvent, TowerShip, Obelisk, Borg, SirenPost, Wanderer, Ghost, UfoShow, Saucer, Wisp, Trifo,
    Box, WandererRefuse, SaucerRefuse,
    // The sound lanes' (the basement fridge's two knocks, the skeleton in the centre chair, a woodchipper's chipping, a
    // camera's shutter and flash taken by the host, and one taken by the client, which is asked of the host).
    Fridge, FridgeQuiet, Skeleton, Chipper, Shutter, ShutterAsk,
    // The graystank event's two saucers: the Firetank's with combat on, the boar's with it off.
    SaucerTank, SaucerBoar
};

// How an arm's step went: not yet (the world lacks what it needs, try again), done, a precondition that cannot hold, or a
// lane that did not do what the arm saw it was to do (a verdict at the step that shows it).
enum class Step : uint8_t { Wait, Done, Invalid, Fail };

struct State {
    float exp[3] = {};   // what the host's act makes: a place, a value or a flag, from the host's expectation mark
    int base = 0;        // CLIENT: the count the arm's effect is judged against, read at its arming
    int base2 = 0;       // and a second one, for an arm whose effect is two counts (the shutter and the flash)
    unsigned c0 = 0;     // CLIENT: how many of the arm's cue had arrived at its arming
    bool join = false;   // the rejoined life: its world starts with none of the host's, and a join's cues are all there is
};
extern State g_s;

// The cue id whose arrival the arm waits for on the client; 0 for an arm with none.
uint32_t CueOf(Arm arm);
// An arm where the client calls what its lane refuses and reads that the body did not run.
bool IsRefusal(Arm arm);
// An arm whose act is the client's own, which its lane sends to the host: the client takes the step, the host reads the effect.
bool IsClientOriginated(Arm arm);
// How many times the host's act may be tried (one per half second) before the arm says INVALID.
int MaxTries(Arm arm);

// The drop saucers (event_cue_drill_saucer.cpp): the arms of one, the event that bears an arm's (null when the eventer
// cannot be set for it), and the arm's saucer nearest a place.
bool IsSaucer(Arm arm);
const char* SaucerEvent(Arm arm);
void* SaucerNear(Arm arm, const ue_wrap::FVector& at);

// HOST. `text` is the expectation said to the client before the host acts.
Step HostPrepare(Arm arm, bool join, std::string& text, std::string& why);
// `armed` is the client's armed mark: its text is ArmedText of the arm.
Step HostAct(Arm arm, const std::string& armed, std::string& why);
// CLIENT: what the "armed" mark says. Only shutter_ask says more than "armed": where the client's body stands.
std::string ArmedText(Arm arm);
// What the host repeats while it waits for the client: see the arms. Wait when the arm repeats nothing.
Step HostAgain(Arm arm, bool rejoining);
// HOST, for a client-originated arm once the client has done its part: whether the effect stands here.
bool HostHolds(Arm arm, std::string& why);

// CLIENT. The baselines are read here; `join` is the rejoined life, which starts from a world with none of the host's.
Step ClientArm(Arm arm, bool join, std::string& why);
void TickWatches(Arm arm);
// A refusal arm: the client's own call, and whether the lane stopped its body. Wait until the watch is live.
Step ClientAct(Arm arm, bool& refused, std::string& why);
// A client-originated arm: the client's own act and what its lane did with it, Fail where the lane sent nothing.
Step ClientOriginate(Arm arm, std::string& why);
bool ParseExpect(const std::string& text);
bool Arrived(Arm arm);
bool Holds(Arm arm, std::string& why);

}  // namespace coop::dev::event_cue_drill::detail
