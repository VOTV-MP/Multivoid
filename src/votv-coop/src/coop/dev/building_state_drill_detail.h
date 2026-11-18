// coop/dev/building_state_drill_detail.h -- the building state drill's private seams between its files (src tree, not
// include/); see coop/dev/building_state_drill.h.

#pragma once

#include "coop/building/building_state.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::building_state_drill::detail {

constexpr const char* kTag = "building-state";

// What each mark judges (the `step` of a building_state::Mark).
constexpr uint8_t kStepUnfinished = 1;  // h1: the unfinished wall stands with the host's key and transform
constexpr uint8_t kStepWall = 2;        // h1: the wall (built from the other unfinished wall) stands, health included
constexpr uint8_t kStepDamaged = 3;     // h2: the wall's health and crack are the host's after a damage
constexpr uint8_t kStepPoster = 4;      // h3: the poster stands with the host's transform
constexpr uint8_t kStepGone = 5;        // h5: the destroyed wall is gone
constexpr uint8_t kStepJoinWall = 6;    // h6: the wall built and damaged inside the join window stands once
constexpr uint8_t kStepSwapUnfinished = 7;  // h7: the unfinished wall the host will build from stands: it is synced
constexpr uint8_t kStepSwapWall = 8;        // h7: the wall it became stands once, and the unfinished copy is gone
constexpr uint8_t kStepJoinUnfinished = 9;  // h6: the first life's unfinished wall stands once in the rejoined world
constexpr uint8_t kStepJoinPoster = 10;     // h6: the first life's poster stands once in the rejoined world
constexpr uint8_t kStepJoinSwapWall = 11;   // h6: the wall h7 built stands once in the rejoined world

// The location, yaw and scale of an actor, as a mark carries them.
struct Pose {
    ue_wrap::FVector loc;
    float            yaw = 0.f;
    ue_wrap::FVector scale;
};

// ---- building_state_drill.cpp: shared state and reads ----

// A verdict said, and the drill over: a FAIL runs no later leg.
bool Done();
void Finish();
template <class... Args>
void End(coop::rig_verdict::Outcome o, const char* fmt, Args... args) {
    coop::rig_verdict::Say(kTag, o, fmt, args...);
    Finish();
}

std::string Narrow(const std::wstring& w);
// 1 for the rejoined client's second life (the rig sets the variable for that process alone), else 0.
bool IsRejoined();
bool ReadPose(void* actor, Pose& out);
// Empty when `have` is the mark's pose (location 1 cm, yaw 0.5 degree, scale exact), else what differs.
std::string PoseDiff(const Pose& have, const coop::building_state::Mark& want);

// ---- building_state_drill_host.cpp ----

void HostTick(coop::net::Session& session);
// The slot's world was captured just now: the rejoin's capture is the one the host stages the join-window wall after.
void HostNoteCaptured(int slot);

// ---- building_state_drill_client.cpp ----

void ClientTick(coop::net::Session& session);
// A mark came off the wire (building_state::SetMarkReceiver), judged here, at the mark.
void ClientOnMark(const coop::building_state::Decoded& op);

}  // namespace coop::dev::building_state_drill::detail
