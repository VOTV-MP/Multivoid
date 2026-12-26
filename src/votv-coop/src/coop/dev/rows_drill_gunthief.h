// coop/dev/rows_drill_gunthief.h -- the gun-thief step of the creature rows' drill, the host's half: its places, and
// the gun in the guest's hand against the host's copy of it (src-local, rows_drill_gunthief_places.cpp). See
// coop/dev/rows_drill.h.

#pragma once

#include "ue_wrap/core/types.h"

#include <algorithm>
#include <cmath>

namespace coop::dev::rows_drill::detail::gun_thief_places {

// Where the step's three stand: the host where the run left them, the gun and the guest 15 m from each other.
struct Layout {
    ue_wrap::FVector host{}, gun{}, guest{};
};
extern Layout g_at;
inline constexpr float kTurns[] = {0.f, 45.f, -45.f, 90.f, -90.f, 135.f, -135.f, 180.f};

// Where a held gun hangs on a walk, as one screen shows it: how far ahead of the body along its way, and how high over
// it. A reading counts once the body has moved since the last one.
struct Hang {
    float ahead = 0.f, up = 0.f, low = 0.f, high = 0.f;  // the first two are sums
    int reads = 0;
    void Add(const ue_wrap::FVector& body, const ue_wrap::FVector& gun) {
        const float x = body.X - last_.X, y = body.Y - last_.Y, way = std::hypot(x, y);
        if (seen_ && way < 5.f) return;
        if (seen_) {
            const float over = gun.Z - body.Z;
            ahead += ((gun.X - body.X) * x + (gun.Y - body.Y) * y) / way;
            up += over;
            low = reads ? (std::min)(low, over) : over;
            high = reads ? (std::max)(high, over) : over;
            ++reads;
        }
        last_ = body;
        seen_ = true;
    }
    float Ahead() const { return reads ? ahead / reads : 0.f; }
    float Up() const { return reads ? up / reads : 0.f; }

private:
    ue_wrap::FVector last_{};
    bool seen_ = false;
};
inline constexpr float kHeldSlackCm = 20.f;  // how far the host's copy of a held gun may be from the hand's

// The place `cm` from `from` along `yaw`, on the NavMesh under the open sky, a body's height over it. Game thread.
bool Spot(const ue_wrap::FVector& from, float cm, float yaw, ue_wrap::FVector& out);
// The first such place by turns from `yaw`. Game thread.
bool SpotAround(const ue_wrap::FVector& from, float cm, float yaw, ue_wrap::FVector& out);
bool LayOut(bool alone);  // fills g_at. Game thread
// Two places 20 m from `lay`, apart from each other and out of the players' reach. Game thread.
bool HoldSpots(const ue_wrap::FVector& lay, ue_wrap::FVector& a, ue_wrap::FVector& b);
void HostLooksAt(const ue_wrap::FVector& at);  // Game thread

// The guest in the pose `pose`, and the host's copy of the gun in their hand where they hold it. Off the game thread.
bool HeldRight(const char* pose);
// The same standing and crouched with the host 2.5 m off, each held while the rig takes its picture, and then on a walk
// of 15 m, where the copy hangs from the guest's body as the gun does on their own screen. Off the game thread.
bool HeldInPoses();

}  // namespace coop::dev::rows_drill::detail::gun_thief_places
