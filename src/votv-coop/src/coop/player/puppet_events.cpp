// coop/player/puppet_events.cpp -- see coop/player/puppet_events.h.

#include "coop/player/puppet_events.h"

#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <array>
#include <vector>

namespace coop::puppet_events {
namespace {

// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
template <typename Fn>
struct List {
    std::vector<Fn> fn;

    bool Add(Fn f) {
        for (Fn known : fn)
            if (known == f) return true;
        fn.push_back(f);
        return true;
    }
};

List<LifeFn> g_life;
List<PoseFn> g_pose;
List<FallFn> g_fall;
List<PlacedFn> g_placed;

std::array<Seen, coop::players::kMaxPeers> g_seen{};
std::array<bool, coop::players::kMaxPeers> g_heldSaid{};  // a slot's first held (pre-ready) pose was logged

}  // namespace

bool AddLifeListener(LifeFn fn) {
    UE_ASSERT_GAME_THREAD("puppet_events::AddLifeListener");
    return fn != nullptr && g_life.Add(fn);
}

bool AddFallListener(FallFn fn) {
    UE_ASSERT_GAME_THREAD("puppet_events::AddFallListener");
    return fn != nullptr && g_fall.Add(fn);
}

void AnnounceFall(uint8_t slot) {
    UE_ASSERT_GAME_THREAD("puppet_events::AnnounceFall");
    if (slot >= coop::players::kMaxPeers) return;
    for (size_t i = 0; i < g_fall.fn.size(); ++i) g_fall.fn[i](slot);
}

bool AddPoseListener(PoseFn fn) {
    UE_ASSERT_GAME_THREAD("puppet_events::AddPoseListener");
    return fn != nullptr && g_pose.Add(fn);
}

bool AddPlacedListener(PlacedFn fn) {
    UE_ASSERT_GAME_THREAD("puppet_events::AddPlacedListener");
    return fn != nullptr && g_placed.Add(fn);
}

void AnnouncePlaced(uint8_t slot) {
    UE_ASSERT_GAME_THREAD("puppet_events::AnnouncePlaced");
    if (slot >= coop::players::kMaxPeers) return;
    for (size_t i = 0; i < g_placed.fn.size(); ++i) g_placed.fn[i](slot);
}

LifeStep StepLife(Seen was, uint8_t healthFrac, bool worldReady) {
    // A pose before the peer's world is ready carries no life state: nothing is learned and nothing is raised.
    if (!worldReady) return {was, false, false};
    // Alive is the test the registry's LifeOf applies to the same stream: any positive health.
    const bool alive = healthFrac > 0;
    const Seen now = alive ? Seen::Alive : Seen::Dead;
    // The first pose of a ready slot has no "from": a death in it is still raised (a peer dead when its puppet
    // appears, a join mid-death, must reach the listeners), an alive first pose raises nothing.
    const bool raise = was != now && (was != Seen::Nothing || !alive);
    return {now, raise, alive};
}

void Announce(uint8_t slot, const coop::net::PoseSnapshot& pose, bool worldReady) {
    UE_ASSERT_GAME_THREAD("puppet_events::Announce");
    if (slot >= coop::players::kMaxPeers) return;
    const LifeStep step = StepLife(g_seen[slot], pose.healthFrac, worldReady);
    g_seen[slot] = step.now;
    if (step.raise)
        for (size_t i = 0; i < g_life.fn.size(); ++i) g_life.fn[i](slot, step.alive);
    if (!worldReady && !g_heldSaid[slot]) {
        // The premise of the gate, measured once per slot: a living sender sends full health (255) until its save resolves
        // (coop/player/local_streams.cpp), which reads alive; this line shows what a pre-ready pose really carried.
        g_heldSaid[slot] = true;
        UE_LOGI("puppet_events: slot %u's first pose before its world is ready carries healthFrac %u -- held as unknown",
                static_cast<unsigned>(slot), static_cast<unsigned>(pose.healthFrac));
    }
    for (size_t i = 0; i < g_pose.fn.size(); ++i) g_pose.fn[i](slot, pose);
}

void ForgetSlot(uint8_t slot) {
    UE_ASSERT_GAME_THREAD("puppet_events::ForgetSlot");
    if (slot >= coop::players::kMaxPeers) return;
    g_seen[slot] = Seen::Nothing;
    g_heldSaid[slot] = false;
}

}  // namespace coop::puppet_events
