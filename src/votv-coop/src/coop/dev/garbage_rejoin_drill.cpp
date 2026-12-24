// coop/dev/garbage_rejoin_drill.cpp -- see coop/dev/garbage_rejoin_drill.h.

#include "coop/dev/garbage_rejoin_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/garbage_sync.h"
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

namespace coop::dev::garbage_rejoin_drill {
namespace {

namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace RV = coop::rig_verdict;

UE_FACT_FN(kRowRanTick, "dev.garbage_rejoin_drill", L"prop_garbageContainer_C", L"ReceiveTick", Dispatch);

constexpr const char*    kTag = "garbage-rejoin";
constexpr const wchar_t* kClass = L"prop_garbageContainer_C";
constexpr const wchar_t* kClassPath = L"/Game/objects/prop_garbageContainer.prop_garbageContainer_C";
constexpr float    kAheadCm = 300.f;    // the container before the client's puppet
constexpr float    kDropCm = 100.f;
constexpr uint64_t kPassCancels = 20;   // about five seconds of one container's ticks
constexpr uint64_t kBoundMs = 120000;   // a time bound only says INVALID
constexpr uint64_t kCheckEveryMs = 250;

enum class Step : uint8_t { Life1Ready, Life1Cancel, Between, Life2Ready, Life2Class, Life2Watch, Done };

// The first life's facts outlive the session: g_step, g_first and g_observing are not put back by OnDisconnect.
Step     g_step = Step::Life1Ready;
void*    g_first = nullptr;          // the class as the first world loaded it
int32_t  g_firstIndex = -1;          // and its place in the object array, which says whether that object still lives
int32_t  g_firstSerial = 0;
bool     g_observing = false;
uint64_t g_stepMs = 0;
uint64_t g_nextMs = 0;
uint64_t g_cancels0 = 0;
bool     g_spawned = false;          // the host: this session's container stands
std::atomic<bool>     g_count{false};   // the client's world is ready: bodies that run are counted
std::atomic<uint64_t> g_ran{0};

bool IsEnabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::garbage_rejoin_drill);
    return s;
}

// A cancelled body never reaches a post observer, so a call here is a body that ran.
void OnTickRan(void* self, void* /*function*/, void* /*params*/) {
    if (!g_count.load(std::memory_order_relaxed)) return;
    void* const cls = R::ClassOf(self);
    if (cls && R::NameEquals(R::NameOf(cls), kClass)) g_ran.fetch_add(1, std::memory_order_relaxed);
}

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}
bool Expired() { return ::GetTickCount64() - g_stepMs > kBoundMs; }

void End(RV::Outcome outcome, const char* why) {
    g_count.store(false, std::memory_order_relaxed);
    RV::Say(kTag, outcome, "%s", why);
    UE_LOGI("garbage-rejoin: DONE");
    Next(Step::Done);
}

bool WorldReady() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void HostTick(const coop::net::Session& session) {
    if (g_spawned) return;
    int slot = 0;
    for (int i = 1; i < coop::net::kMaxPeers && !slot; ++i)
        if (session.IsSlotWorldReady(i)) slot = i;
    if (!slot) return;
    void* puppet = coop::puppet_drive::Puppet(slot).GetActor();   // spawned once the peer's pose arrives
    ue_wrap::FVector at{};
    if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) return;
    ue_wrap::FVector fwd = E::GetActorForwardVector(puppet);
    if (fwd.X == 0.f && fwd.Y == 0.f) fwd = {1.f, 0.f, 0.f};
    void* cls = ue_wrap::asset_load::LoadObjectByPath(kClassPath);
    void* box = cls ? E::SpawnActor(cls, {at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z + kDropCm}) : nullptr;
    g_spawned = true;
    UE_LOGI("garbage-rejoin: the host's container beside slot %d %s", slot, box ? "stands" : "did not spawn");
}

void ClientTick() {
    switch (g_step) {
    case Step::Life1Ready: {
        if (!WorldReady()) return;
        g_first = ue_wrap::object_index::ClassByName(kClass);
        if (g_first) {
            g_firstIndex = R::InternalIndexOf(g_first);
            g_firstSerial = R::AllocateSlotSerial(g_firstIndex);
        }
        if (g_first && !g_observing) {
            const ue_wrap::facts::Resolved fn = ue_wrap::facts::ResolveOn(kRowRanTick, g_first);
            g_observing = fn && GT::RegisterPostObserver(fn, &OnTickRan);
        }
        if (!g_observing) {
            if (!g_stepMs) Next(Step::Life1Ready);
            else if (Expired()) End(RV::Outcome::Invalid, "no garbage container's ReceiveTick could be observed");
            return;
        }
        g_cancels0 = coop::garbage_sync::ContainerCancels();
        g_ran.store(0, std::memory_order_relaxed);
        g_count.store(true, std::memory_order_relaxed);
        Next(Step::Life1Cancel);
        return;
    }
    case Step::Life1Cancel: {
        const uint64_t cancels = coop::garbage_sync::ContainerCancels() - g_cancels0;
        if (!cancels) {
            if (Expired()) End(RV::Outcome::Invalid, "no garbage container's body was cancelled in the first world");
            return;
        }
        g_count.store(false, std::memory_order_relaxed);
        UE_LOGI("garbage-rejoin: LIFE1 DONE class=%p cancels=%llu ran=%llu", g_first,
                static_cast<unsigned long long>(cancels), static_cast<unsigned long long>(g_ran.load()));
        Next(Step::Between);
        return;
    }
    case Step::Between: return;   // until the session ends
    case Step::Life2Ready: {
        if (!WorldReady()) return;
        g_cancels0 = coop::garbage_sync::ContainerCancels();
        g_ran.store(0, std::memory_order_relaxed);
        g_count.store(true, std::memory_order_relaxed);   // from the ready on, whether or not the class is found yet
        Next(Step::Life2Class);
        return;
    }
    case Step::Life2Class: {
        void* const second = ue_wrap::object_index::ClassByName(kClass);
        if (!second) {
            if (Expired()) End(RV::Outcome::Invalid, "the second world never loaded the garbage container's class");
            return;
        }
        if (second == g_first) {
            const bool stayed = R::IsLiveByIndex(g_first, g_firstIndex) && R::SlotSerial(g_firstIndex) == g_firstSerial;
            End(RV::Outcome::Invalid, stayed ? "the class stayed loaded between the two worlds: nothing was measured"
                                             : "the class came back at the same address: nothing was measured");
            return;
        }
        UE_LOGI("garbage-rejoin: the second world's class=%p, the first's %p", second, g_first);
        Next(Step::Life2Watch);
        return;
    }
    case Step::Life2Watch: {
        const uint64_t ran = g_ran.load(std::memory_order_relaxed);
        const uint64_t cancels = coop::garbage_sync::ContainerCancels() - g_cancels0;
        char why[200];
        if (ran) {
            std::snprintf(why, sizeof(why), "a garbage container's body ran in the second world (%llu ran, %llu cancelled)",
                          static_cast<unsigned long long>(ran), static_cast<unsigned long long>(cancels));
            End(RV::Outcome::Fail, why);
            return;
        }
        if (cancels >= kPassCancels) {
            std::snprintf(why, sizeof(why), "%llu bodies cancelled in the second world and none ran",
                          static_cast<unsigned long long>(cancels));
            End(RV::Outcome::Pass, why);
            return;
        }
        if (Expired()) End(RV::Outcome::Invalid, "too few garbage container ticks in the second world");
        return;
    }
    case Step::Done: return;
    }
}

}  // namespace

void Tick(const coop::net::Session* session) {
    if (!IsEnabled() || !session || !session->connected()) return;
    const uint64_t now = ::GetTickCount64();
    // A body that ran is read every tick; the rest four times a second.
    if (g_step != Step::Life2Watch && now < g_nextMs) return;
    g_nextMs = now + kCheckEveryMs;
    if (session->role() == coop::net::Role::Host) HostTick(*session);
    else ClientTick();
}

void OnDisconnect() {
    if (!IsEnabled()) return;
    g_count.store(false, std::memory_order_relaxed);
    g_spawned = false;
    g_nextMs = 0;
    if (g_step == Step::Between || g_step == Step::Life2Ready || g_step == Step::Life2Class || g_step == Step::Life2Watch) {
        Next(Step::Life2Ready);
    } else if (g_step != Step::Done) {
        g_step = Step::Life1Ready;
        g_stepMs = 0;
    }
}

}  // namespace coop::dev::garbage_rejoin_drill
