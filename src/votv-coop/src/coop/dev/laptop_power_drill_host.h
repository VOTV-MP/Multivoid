// coop/dev/laptop_power_drill_host.h -- what the host's two sources of coop/dev/laptop_power_drill share: the run's
// state and the means a step is made of. The walk arm is in laptop_power_drill_host.cpp, the join and alone arms in
// laptop_power_drill_arms.cpp. Private to the drill's sources.

#pragma once

#include "laptop_power_drill_detail.h"

namespace coop::dev::laptop_power_drill::detail::host {

// The client's answer to the last Ask.
struct Answer {
    bool     in = false;
    bool     opened = false, hostKnown = false, firstChain = false;
    uint32_t sounds = 0, presses = 0, shortened = 0;
};

// Where a step began: the host's counts, which a step's delta is read from.
struct Base {
    uint32_t armed = 0;    // chains the host's computer started
    uint64_t refused = 0;  // requests the host refused
    uint64_t asked = 0, served = 0;
};

struct Run {
    bool     clientReady = false;
    bool     atComputer = false;
    uint32_t pressedStep = 0;  // the last step whose press the client said it made
    uint32_t askSeq = 0;
    Answer   answer;
    Base     base;
    // The first chain each peer started in this step, by the machine's tick count (both peers run on one machine).
    bool     hostStarted = false, clientStarted = false;
    uint32_t hostStart = 0, clientStart = 0;
    // What the host's watch saw, cleared as a step asks for it.
    bool     sawUnknownTarget = false;
    bool     sawSecondResume = false;
    bool     leaveAsked = false;  // the client was told to leave: this run outlives its session
    uint64_t boundAt = 0;         // the start of the wait in progress; 0 none
    bool     begun = false;       // a first word or step ran
};
Run& State();

// A step's bases and its sightings start here.
void NewStep();
uint32_t ArmedSince();
uint64_t RefusedSince();
// Every request the host took since the step began has been served or refused.
bool Answered();

// Ask the client for its settled state; the host's computer goes with the question.
void Ask(coop::net::Session& s, const coop::laptop_power::View& v);

// Throw the light breaker, or put it back. False, the run INVALID, when the panel did not take the press.
bool Flip(bool wantOn);

// A wait that must end: past its bound the run is INVALID, naming `what`. Reset with EndWait.
void Bound(const char* what);
void EndWait();

// The two chains' starts in this step, said as text; empty when one peer started none.
const char* GapText(char (&out)[96]);

void JoinOnTick(coop::net::Session& s);
void JoinMidTick(coop::net::Session& s);
void AloneTick(coop::net::Session& s);

}  // namespace coop::dev::laptop_power_drill::detail::host
