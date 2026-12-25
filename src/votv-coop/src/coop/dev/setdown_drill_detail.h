// coop/dev/setdown_drill_detail.h -- co-located private header of the set-down drill (coop/dev/setdown_drill.h).

#pragma once

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::setdown_drill::detail {

constexpr const char* kTag = "setdown";   // the drill's name on its `rig: VERDICT` line

enum class Case { Clear, Press };
constexpr int kCases = 2;
inline const char* CaseName(int i) {
    static const char* const kNames[kCases] = {"clear", "press"};
    return kNames[i];
}

constexpr float kLiftCm  = 80.f;    // the spawn's lift above the measured floor, so the prop falls to rest
constexpr float kHalfCm  = 150.f;   // the footprint kept clear round the prop
constexpr float kCrowdCm = 400.f;   // another instance of its class within this of the spot turns the spot away
constexpr float kFindCm  = 700.f;   // the client's search radius round the host's measured spot
constexpr float kNearCm  = 10.f;    // against it: the figure's capsule edge within this of the prop's collision

// Time bounds say INVALID and nothing else. The one measured length is a case's cap, on the client.
constexpr uint64_t kBindBoundMs = 240000;   // a spawn to its ids and its rest, a find of the copy, a rest or a line at hand
constexpr uint64_t kStepBoundMs = 360000;   // a wait for the other peer's next step: the longest walk included
constexpr uint64_t kCaseCapMs   = 12000;    // a case's length, at most
constexpr uint64_t kFreeMs      = 1000;     // a case ends once the copy was parked and has been free this long, but a press
                                            // told to stand ends at the cap

// The chat lines the two peers say. The host's ready carries the measured floor spot and the prop's class; the client's case
// line goes before its set-down; the host's stand line tells the client of a press to stop walking and stand; the client's
// done line carries `free` or `cap` and for how many ms its copy was parked. In the held case the client's held line stands for
// all of those after the ready: it keeps the prop still in its hand.
inline std::string ReadyPrefix() { return "setdown ready "; }
inline std::string CaseLine(int c) { return std::string("setdown case ") + CaseName(c); }
inline std::string StandLine() { return "setdown stand"; }
inline std::string HeldLine() { return "setdown held"; }
inline std::string DonePrefix(int c) { return std::string("setdown done ") + CaseName(c) + " "; }

// True when the row setdown_held is set: the run is the held case and no other.
bool HeldCase();
// True once this peer said INVALID: nothing further runs.
bool Over();
// A new session runs the drill again.
void Rearm();
// The distance in cm from a character's place, its height moved to the prop's middle as far as its capsule reaches, to the
// prop's collision; -1 when a read failed. The character's place is its capsule's middle, far above a low prop, so both
// peers measure contact this way. Game thread.
float DistanceAtPropHeight(void* character, void* prop, float propMidZ);
// Says what this peer waits on, once per change of the text, so a step that never proceeds names its wait in the log.
void Wait(char who, const char* fmt, ...);
// The dead marker: an INVALID line naming the peer and the reason, and the rig's INVALID verdict, once.
void Invalid(char who, const char* fmt, ...);

namespace host {
void Tick(coop::net::Session& s);
void Reset();
}  // namespace host

namespace client {
void Tick(coop::net::Session& s);
void Reset();
}  // namespace client

// The host's half of the held case, on the bound prop and the client's slot. True once it said PASS or FAIL.
namespace held {
bool Tick(void* prop, int slot);
void Reset();
}  // namespace held

}  // namespace coop::dev::setdown_drill::detail
