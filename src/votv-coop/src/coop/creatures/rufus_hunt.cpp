// coop/creatures/rufus_hunt.cpp -- see coop/creatures/rufus_hunt.h.

#include "coop/creatures/rufus_hunt.h"

#include "coop/creatures/served_player.h"
#include "coop/creatures/walker_target.h"  // ClientBody
#include "coop/dev/goose_red.h"            // [dev] the goose drill's red arms
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace coop::rufus_hunt {
namespace {

namespace E  = ue_wrap::engine;
namespace PL = coop::players;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowGraph, "rufus_hunt", L"rufus_C", L"ExecuteUbergraph_rufus", Declared);
constexpr int kTagGraph = 0x52554601;  // 'RUF' 1

// The reads it makes of "the player". Its tick's GetPlayerPawn(0), which shows this machine's overlay by this machine's
// distance, stays the host's.
constexpr uint8_t kSeams = SP::kPlayerCamera | SP::kPlayerCharacter | SP::kMainPlayer;

// Its poll overlaps a sphere of 150 cm with a body; from centre to centre that is under this.
constexpr float kTouchCm = 300.f;

// The entries of its graph this module tells apart, as EntryPoint values.
constexpr int32_t kEntryBeginPlay = 4128;
constexpr int32_t kEntryDestroyed = 4430;
constexpr int32_t kEntryTick = 4566;
constexpr int32_t kEntryPoll = 274;  // the grab's poll, resumed every 0.3 s
constexpr int32_t kEntryWalk = 15;  // a new walk, resumed at the last one's end

R::ParamOffset g_entry{L"EntryPoint"};
std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;

struct Hunter {
    R::SlotId idx;
    uint8_t   slot = PL::kPeerIdHost;
    bool      ending = false;  // its held player left: it is being destroyed
};
std::unordered_map<void*, Hunter> g_hunters;
uint32_t g_switches = 0;
uint32_t g_idlePolls = 0, g_hurtsAsked = 0;  // [dev] the goose drill's counts

// The bodies on which this module wrote their player's death. By slot.
ue_wrap::CachedObjRef g_deadBody[PL::kMaxPeers];
bool g_anyDead = false;

// A host picks with a guest connected, and for the Rufus that still name a guest after the last one left.
bool Picks(void* rufus) {
    auto* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return false;
    if (s->connected()) return true;
    const auto it = g_hunters.find(rufus);
    return it != g_hunters.end() && it->second.slot != PL::kPeerIdHost;
}

// Whether it holds a player: its `grabb`, at one place in the class and its child.
int32_t g_holdOff = -1;
uint8_t g_holdMask = 0;

bool Holding(void* rufus) {
    if (g_holdOff < 0 && !R::FindBoolProperty(R::ClassOf(rufus), L"grabb", g_holdOff, g_holdMask)) g_holdOff = -1;
    return g_holdOff >= 0 && (static_cast<const uint8_t*>(rufus)[g_holdOff] & g_holdMask) != 0;
}

void WriteHolding(void* rufus, bool on) {
    uint8_t& b = static_cast<uint8_t*>(rufus)[g_holdOff];
    b = on ? static_cast<uint8_t>(b | g_holdMask) : static_cast<uint8_t>(b & ~g_holdMask);
}

// The Rufus whose tick runs now with its hold hidden (OnGraphPre); OnGraphPost gives it back. Game thread.
void* g_hidden = nullptr;

uint8_t Pick(const ue_wrap::FVector& at) {
    constexpr float kNone = (std::numeric_limits<float>::max)();
    float touching = kTouchCm * kTouchCm, nearest = kNone;
    uint8_t touched = PL::kMaxPeers, alive = PL::kPeerIdHost;
    for (uint8_t slot = 0; slot < PL::kMaxPeers; ++slot) {
        const bool host = slot == PL::kPeerIdHost;
        if (host ? coop::level_visit::CurrentLevel() != nullptr : coop::level_visit::SlotBelow(slot)) continue;
        void* const body = host ? PL::Registry::Get().Local() : coop::walker_target::ClientBody(slot);
        ue_wrap::FVector p{};
        if (!body || !E::TryGetActorLocation(body, p)) continue;
        const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z;
        const float d = dx * dx + dy * dy + dz * dz;
        if (d <= touching) {
            touching = d;
            touched = slot;
        }
        if (d < nearest &&
            (host ? SP::HostAlive(body) : PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Alive)) {
            nearest = d;
            alive = slot;
        }
    }
    return touched != PL::kMaxPeers ? touched : alive;
}

// The player it held left: nothing is there to hold, and its next reads would name the host. It ends, for everyone.
void End(void* rufus, Hunter& h) {
    if (h.ending) return;
    h.ending = true;
    ue_wrap::CachedObjRef ref;
    ref.Set(rufus);
    ue_wrap::game_thread::Post([ref]() mutable {
        if (void* const live = ref.Alive() ? ref.Get() : nullptr) E::DestroyActor(live);
    });
    UE_LOGI("rufus_hunt: the player a Rufus held left -- it ends");
}

sg::Verdict OnGraphPre(const sg::Call& c) {
    if (!c.object || !Picks(c.object)) return sg::Verdict::Run;
    const int32_t off = g_entry.Of(c.function);
    int32_t entry = -1;
    if (off < 0 || !c.locals) return sg::Verdict::Run;
    std::memcpy(&entry, c.locals + off, sizeof(entry));
    const R::SlotId idx = R::SlotOf(c.object);
    Hunter& h = g_hunters[c.object];
    if (h.idx != idx) {
        h = Hunter{};
        h.idx = idx;
    }
    if (h.ending) return entry == kEntryDestroyed ? sg::Verdict::Run : sg::Verdict::Cancel;
    if (Holding(c.object)) {
        if (h.slot == PL::kPeerIdHost || entry == kEntryDestroyed) return sg::Verdict::Run;
        if (!PL::Registry::Get().Puppet(h.slot)) {
            End(c.object, h);
            return sg::Verdict::Cancel;
        }
        // Its tick shows this machine's overlay, turns its mesh, and pulls the held body into its arms. A guest's body stands
        // where its own machine says, so the tick runs as of a Rufus that holds nobody.
        if (entry == kEntryTick) {
            WriteHolding(c.object, false);
            g_hidden = c.object;
        }
        return sg::Verdict::Run;
    }
    if (entry != kEntryBeginPlay && entry != kEntryPoll && entry != kEntryWalk) return sg::Verdict::Run;
    if (entry == kEntryPoll) ++g_idlePolls;
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return sg::Verdict::Run;
    const uint8_t slot = Pick(at);
    if (slot != h.slot && (++g_switches <= 5 || g_switches % 200 == 0))
        UE_LOGI("rufus_hunt: a Rufus goes for slot %u (#%u)", static_cast<unsigned>(slot), g_switches);
    h.slot = slot;
    if (coop::dev::goose_red::Is(coop::dev::goose_red::Red::Serve)) return sg::Verdict::Run;  // [dev] red serve
    // The host's slot withdraws the record. A guest it cannot be served with is not the one it goes for: it reads the host.
    if (!SP::Serve(c.object, slot, kSeams)) h.slot = PL::kPeerIdHost;
    return sg::Verdict::Run;
}

void OnGraphPost(const sg::Call& c) {
    if (!g_hidden || g_hidden != c.object) return;
    g_hidden = nullptr;
    WriteHolding(c.object, true);
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("rufus_hunt::Install");
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    if (!sg::WatchName(kRowGraph, kTagGraph, &OnGraphPre, &OnGraphPost))
        UE_LOGE("rufus_hunt: the watch on the Rufus's graph was refused -- they go for the host alone");
}

void Tick() {
    for (auto it = g_hunters.begin(); it != g_hunters.end();) {
        if (!R::IsLiveAt(it->first, it->second.idx)) it = g_hunters.erase(it);
        else ++it;
    }
    if (!g_anyDead) return;
    g_anyDead = false;
    for (uint8_t slot = 0; slot < PL::kMaxPeers; ++slot) {
        ue_wrap::CachedObjRef& body = g_deadBody[slot];
        if (!body.Alive()) {
            body.Reset();
        } else if (PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Alive) {
            E::WriteMainPlayerDead(body.Get(), false);
            body.Reset();
        } else {
            g_anyDead = true;
        }
    }
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    g_hunters.clear();
    for (ue_wrap::CachedObjRef& body : g_deadBody) body.Reset();
    g_anyDead = false;
}

bool HurtReaches(void* puppet, unsigned char slot) {
    if (slot == PL::kPeerIdHost || slot >= PL::kMaxPeers) return false;
    ++g_hurtsAsked;
    if (coop::dev::goose_red::Is(coop::dev::goose_red::Red::Hit)) return false;  // [dev] red hit
    if (PL::Registry::Get().LifeOf(slot) == PL::PuppetLife::Alive) return true;
    if (!g_deadBody[slot].Is(puppet) && E::WriteMainPlayerDead(puppet, true)) {
        g_deadBody[slot].Set(puppet);
        g_anyDead = true;
    }
    return false;
}

uint32_t IdlePolls() { return g_idlePolls; }

uint32_t HurtsAsked() { return g_hurtsAsked; }

}  // namespace coop::rufus_hunt
