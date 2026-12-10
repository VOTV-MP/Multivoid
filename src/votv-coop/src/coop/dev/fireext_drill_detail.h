// coop/dev/fireext_drill_detail.h -- co-located private header of the fire extinguisher drill (coop/dev/fireext_drill.h):
// what the runaway arm (fireext_drill_runaway.cpp) and the foam arms (fireext_drill_foam.cpp, fireext_drill_foam_join.cpp)
// share with the drill's other arms (fireext_drill.cpp).

#pragma once

#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::fireext_drill::detail {

enum class Step { WaitJoin, WalkTo, Grab, WalkAway, Rest, Damage, RunRest, WaitClient, Leg2Spawn, Leg2Wait, Done, Invalid };

struct Watched {
    ue_wrap::CachedObjRef ref;
    std::wstring key;
    ue_wrap::FVector start{}, printed{};
    bool frozen = false, mounted = false, gone = false;
    bool unread = false;              // its location could not be read: said once, and no reader reads it again
    int thrusting = 0, spraying = 0;  // a drop hard enough starts the runaway thrust; -1 = unread
};

// The extinguishers both peers watch, the acting peer's step, and the target it took off its mount.
extern std::vector<Watched> g_watched;
extern Step g_step;
extern ue_wrap::CachedObjRef g_target;
extern std::wstring g_targetKey;

// The run's dead marker (an INVALID line, and the running arm's INVALID verdict), the move to another step, and the target's
// place logged under `what`. Game thread.
void Invalid(const char* why);
void Go(Step s);
void LogTarget(const char* what);

// The verdict tag of the running arm (fireext-runaway, fireext-spray or fireext-spray-join); null for an arm with none.
const char* VerdictTag();

// The runaway arm: the host's steps once the extinguisher is dropped, the client's tick, and the session end.
void RunawayHostStep(void* player);
void RunawayClientTick();
void RunawayReset();

// The foam arms (fireext_drill_foam.cpp): one tick of this peer's steps, `join` for spray_join, and the session end. The
// spray_join host ticks before any client has connected.
void FoamTick(coop::net::Session& session, bool join);
void FoamReset();

// The spray_join arm (fireext_drill_foam_join.cpp): the host's steps, the joiner's, and the arm's own state cleared at the session end.
void FoamJoinHost(coop::net::Session& session);
void FoamJoinClient();
void FoamJoinReset();

// What the foam arms share (defined in fireext_drill_foam.cpp): the arm's verdict and log lines, its step clock, and the reads of the
// extinguisher, the player and the targets' places. A step waits on an event and `Late` only says INVALID after its bound.
namespace foam {

inline constexpr const wchar_t* kExtCls = L"prop_fireExt_C";
inline constexpr uint64_t kLocalBoundMs = 120000;   // a step that waits on this peer's own state, INVALID only
inline constexpr uint64_t kPeerBoundMs = 480000;    // a step that waits on the other peer or a join, INVALID only

void Fact(const char* fmt, ...);
void Invalid(const char* why);
void Verdict(coop::rig_verdict::Outcome o, const char* fmt, ...);
bool Late(uint64_t boundMs, const char* why);   // true when the bound ran out (the arm has said INVALID)
void Stamp();                                   // a step begins: its clock restarts

bool IsExt(void* o);
int Firing(void* ext);
int Active(void* ext);
float Life(void* ext);
uint32_t EidOf(void* actor);
void* LiveProp(uint32_t eid);
void* Local();
void* SpawnTarget(void* me, const wchar_t* cls, const wchar_t* path, float fwdCm);
bool ClientMayStart();
bool NumberAfter(const std::string& prefix, double& out);
bool AtRest(ue_wrap::CachedObjRef& ref, uint32_t& eid, bool host);
bool PressFire(void* me);
void ReleaseFire(void* me);

}  // namespace foam

}  // namespace coop::dev::fireext_drill::detail
