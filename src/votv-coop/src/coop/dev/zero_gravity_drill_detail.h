// coop/dev/zero_gravity_drill_detail.h -- what the zero gravity drill's frame (zero_gravity_drill.cpp: the stand,
// the noted places, the [AGRAV] lines) and its three arms with a verdict (zero_gravity_drill_arms.cpp: circle and
// alone; zero_gravity_drill_join.cpp) share.

#pragma once

#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/world/zero_gravity.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdint>
#include <vector>

namespace coop {
class RemotePlayer;
namespace net { class Session; }
}  // namespace coop

namespace coop::dev::zero_gravity_drill::detail {

enum class Arm : uint8_t { Off, Look, Join, Circle, Alone };

// The placed trigger (trigger_agrav_C); null in a world without one.
void* Trigger();

// Its own words: how far the ship is shown (`aa`, 0 to 1), how many props it gathered, whether its light is
// visible and whether its hum is active.
struct Event { bool read = false; float shown = 0.f; int props = 0; bool light = false, hum = false; };
Event ReadEvent();

// True for a prop noted within the event's circle round the bed.
bool Noted(uint32_t id);

inline float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Every live prop with an element id: its id, actor and place. Game thread.
template <class Fn>
void EachProp(Fn&& fn) {
    namespace EL = coop::element;
    static std::vector<EL::Registry::ActorIdPair> rows;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, rows);
    for (const auto& row : rows) {
        ue_wrap::FVector at{};
        if (row.Live() && ue_wrap::engine::TryGetActorLocation(row.actor, at))
            fn(static_cast<uint32_t>(row.id), row.actor, at);
    }
}

// What one tick of an arm is given.
struct Tick {
    coop::net::Session* session = nullptr;
    Arm      arm = Arm::Off;
    bool     host = false;
    void*    me = nullptr;           // this peer's player
    ue_wrap::FVector at{};           // and where it stands
    ue_wrap::FVector bed{};          // the middle of what is watched
    uint64_t ms = 0;
    uint64_t arrivedMs = 0;          // when this peer stood at its stand; 0 for a host that was not brought to one
};

// Open the marker lane. Game thread.
void ArmsInstall();

// One tick of an arm, from the tick this peer has noted its places. True when this peer's part is over.
bool ArmTick(const Tick& t);

// A step the frame could not run: the host says INVALID, a guest tells its host.
void FrameInvalid(coop::net::Session& s, Arm arm, bool host, const char* why);

// The session ended: back to the start.
void ArmsReset();

// -- what the arm files share (zero_gravity_drill_arms.cpp, zero_gravity_drill_join.cpp) -------------------------

// A step's word, in the top byte of a kZeroGravity marker, its value below it.
enum class Word : uint8_t {
    None = 0,
    // guest to host
    Noted, GuestInvalid, WalkBegin, WalkEnd, PhotoTaken, Streamed, Report,
    // host to guest
    Ended, Aim, Shoot, Stop
};

// This peer's run: whether its part is over, and for the host its current wait and the counts at its fire.
struct Run {
    bool     over = false;
    uint64_t sinceMs = 0;
    coop::zero_gravity::Seen base{};
};
extern Run g_run;

inline constexpr uint64_t kPeerMs = 600000;    // a guest that never came: INVALID
inline constexpr uint64_t kAnswerMs = 60000;   // an answer, an aim or the ship's fade that never came: INVALID

void Send(Word word, uint32_t value);

// The host's one verdict: said, the guest told to run no further leg, and the run over.
void Pass(const Tick& t, const char* fmt, ...);
void Fail(const Tick& t, const char* fmt, ...);
void InvalidArm(Arm arm, const char* fmt, ...);

// A step the guest could not run: its host is told and says INVALID.
void GuestInvalid(const char* why);

// The first world-ready guest's puppet with a pose; null with none.
coop::RemotePlayer* Guest(coop::net::Session& s);

// HOST: fire the event. False, INVALID said, when it was not fired.
bool Fire(const Tick& t);
// HOST: the bounds of a wait for the event's begin and end.
void BoundEvent(const Tick& t);

// The join arm, in zero_gravity_drill_join.cpp.
void JoinHostTick(const Tick& t);
void JoinGuestTick(const Tick& t);
void JoinHostWord(const Tick& t, Word word, uint32_t value);
void JoinGuestEnded(const Tick& t);   // the host's word that the event ended
void JoinReset();                     // the guest's walk, if one runs, is ended

}  // namespace coop::dev::zero_gravity_drill::detail
