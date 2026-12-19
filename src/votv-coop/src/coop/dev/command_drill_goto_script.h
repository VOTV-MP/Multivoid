// coop/dev/command_drill_goto_script.h -- the goto drill's scripts: what each peer of each arm does, step by step.
// Private to coop/dev. Dev only.
//
// A peer's script is a table of Ops, read in order by command_drill_goto.cpp; the lines the peers say to hand over to
// each other, and the two permission nodes the host grants.

#pragma once

#include "command_drill_goto_state.h"  // co-located private header

#include <cstdint>

namespace coop::dev::goto_script {

namespace GS = coop::dev::goto_state;

inline constexpr float kLegCm = 2000.f;                              // a 20 m leg: the walker stands this far off
inline constexpr const char* kGoLine = "[CMD-DRILL] go";
inline constexpr const char* kHostWalkLine = "[CMD-DRILL] H walk";
inline constexpr const char* kHostDoneLine = "[CMD-DRILL] H done";
inline constexpr const char* kClientDoneLine = "[CMD-DRILL] A done";
inline constexpr const char *kHostFailLine = "[CMD-DRILL] H failed", *kClientFailLine = "[CMD-DRILL] A failed";
inline constexpr const char *kTpNode = "multivoid.tp", *kTphereNode = "multivoid.tphere";

enum class Kind : uint8_t { WaitPeers, WaitGo, Say, WaitCue, Grant, Revoke, Leg, Deny, Hold, State, Finish, End };

// One step of a peer's script. A Leg walks to a ring about `slot`, runs `verb` on `slot` and judges the
// move; ringCm 0 is the long leg. A Deny runs `verb` on the host and expects the permission refusal. A Grant
// or Revoke is the host's `/mv user #<n> permission set|unset <text>` on player `slot`, ended by /mv's reply.
struct Op {
    Kind kind;
    const char* text = "";
    const char* verb = "";
    int slot = 0;
    float ringCm = 0.f;
    GS::Subject state = GS::Subject::Stand;
};

inline const Op kGrantTp = {Kind::Grant, kTpNode, "", 1}, kGrantTphere = {Kind::Grant, kTphereNode, "", 1};
inline const Op kRevokeTp = {Kind::Revoke, kTpNode, "", 1}, kRevokeTphere = {Kind::Revoke, kTphereNode, "", 1};
inline const Op kHostGoto[] = {{Kind::WaitPeers}, kGrantTp, kGrantTphere, {Kind::Say, kGoLine},
                               {Kind::WaitCue, kHostWalkLine}, {Kind::Leg, "host to A", "tp", 1, kLegCm},
                               {Kind::Say, kHostDoneLine}, {Kind::WaitCue, kClientDoneLine}, kRevokeTp, kRevokeTphere,
                               {Kind::Finish}};
inline const Op kHostState[] = {{Kind::WaitPeers}, kGrantTp, kGrantTphere, {Kind::Say, kGoLine},
                                {Kind::WaitCue, kClientDoneLine}, kRevokeTp, kRevokeTphere, {Kind::Finish}};
inline const Op kHostRevoke[] = {kRevokeTp, kRevokeTphere, {Kind::End}};   // the way out of an arm that stopped granted
// gotodeny owns its precondition: both nodes are unset, and confirmed so, before the client runs its commands.
inline const Op kHostOnly[] = {{Kind::WaitPeers}, kRevokeTp, kRevokeTphere, {Kind::Say, kGoLine}, {Kind::End}};
inline const Op kClientGoto[] = {{Kind::WaitGo}, {Kind::Leg, "A to host", "tp", 0, kLegCm}, {Kind::Say, kHostWalkLine},
                                 {Kind::WaitCue, kHostDoneLine}, {Kind::Leg, "A to B", "tp", 2, kLegCm},
                                 {Kind::Leg, "B to A", "tphere", 2, kLegCm},
                                 {Kind::Leg, "A to host, long", "tp", 0, 0.f},
                                 {Kind::Say, kClientDoneLine}, {Kind::Finish}};
inline const Op kClientDeny[] = {{Kind::WaitGo}, {Kind::Deny, "", "tp"}, {Kind::Deny, "", "tphere"}, {Kind::Hold},
                                 {Kind::Finish}};
// A state leg after the first stands off the host (ringCm) so /tp has a move to make; seated walks to an ATV.
inline const Op kClientState[] = {{Kind::WaitGo}, {Kind::State, "stand", "", 0, 0.f, GS::Subject::Stand},
                                  {Kind::State, "ragdolled", "", 0, kLegCm, GS::Subject::Ragdoll},
                                  {Kind::State, "dead", "", 0, kLegCm, GS::Subject::Dead},
                                  {Kind::State, "seated", "", 0, 0.f, GS::Subject::Seated},
                                  {Kind::Say, kClientDoneLine},
                                  {Kind::Finish}};
inline const Op kIdle[] = {{Kind::End}};

}  // namespace coop::dev::goto_script
