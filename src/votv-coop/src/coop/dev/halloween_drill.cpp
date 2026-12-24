// coop/dev/halloween_drill.cpp -- see coop/dev/halloween_drill.h.

#include "coop/dev/halloween_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/world_actor_sync.h"

#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/halloween.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::halloween_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace H  = ue_wrap::halloween;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

constexpr const char* kVerdict = "halloween";
constexpr const char* kHead    = "[HALLOWEEN-DRILL] ";
constexpr uint64_t kSettleMs   = 4000;     // an act on one machine to the other's read
constexpr uint64_t kBoundMs    = 240000;   // any wait; past it the run says INVALID
constexpr float kNearCm        = 150.f;    // the host's places, from the taker
constexpr float kFarCm         = 1200.f;   // the client's own place

enum class Arm : uint8_t { Off, Run, Join };
Arm Mode() {
    static const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::halloween_drill);
    static const Arm arm = v == "run" ? Arm::Run : v == "join" ? Arm::Join : Arm::Off;
    return arm;
}

enum class Step : uint8_t { Arm, Minted, ClientTook, HostTook, Await, Done };
Step g_step = Step::Arm;
uint64_t g_stepMs = 0;
int g_minted = 0;           // HOST: its pumpkins after the mint
int g_afterClient = -1;     // HOST: its count after slot 1's take

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
uint64_t InStep() { return ::GetTickCount64() - g_stepMs; }
bool Expired() { return InStep() > kBoundMs; }
std::string W(const std::string& s) { return kHead + s; }

void Tell(const std::string& s) {
    UE_LOGI("%ssays: %s", kHead, s.c_str());
    DC::Say(W(s));
}

bool Place(const ue_wrap::FVector& at) {
    void* const cls = ue_wrap::object_index::ClassByName(L"halloweenPumpkinLocation_C");
    void* const place = cls ? E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{}) : nullptr;
    return place && E::FinishDeferredSpawn(place, at, ue_wrap::FRotator{});
}

// The mode's master on this machine, `places` pumpkin places `beside` cm from `body`, and the mint.
bool Mint(void* body, float beside, int places) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/halloweenMaster.halloweenMaster_C");
    void* const gm = ue_wrap::world_singleton::Gamemode();
    const int32_t off = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"halloweenMaster") : -1;
    ue_wrap::FVector at{};
    if (!cls || off < 0 || !body || !E::TryGetActorLocation(body, at)) return false;
    void* const master = E::BeginDeferredSpawn(cls, at, ue_wrap::FRotator{});
    if (!master) return false;
    *reinterpret_cast<void**>(static_cast<uint8_t*>(gm) + off) = master;
    for (int i = 0; i < places; ++i)
        if (!Place({at.X + beside, at.Y + 80.f * i, at.Z})) return false;
    return ue_wrap::component_calls::CallParamlessNamed(master, L"intComs_gamemodeBeginPlay");
}

struct Held { int copies = 0, own = 0; void* nearest = nullptr; };
Held Look() {
    Held h;
    ue_wrap::FVector me{};
    void* const body = coop::players::Registry::Get().Local();
    const bool placed = body && E::TryGetActorLocation(body, me);
    float best = 1e12f;
    for (void* p : H::Pumpkins()) {
        ++(coop::world_actor_sync::IsMirroredActor(p) ? h.copies : h.own);
        ue_wrap::FVector at{};
        if (!placed || !E::TryGetActorLocation(p, at)) continue;
        const float dx = at.X - me.X, dy = at.Y - me.Y, dz = at.Z - me.Z, d = dx * dx + dy * dy + dz * dz;
        if (d < best) { best = d; h.nearest = p; }
    }
    return h;
}

bool TakeNearest() {
    void* const p = Look().nearest;
    return p && ue_wrap::prop_use::CallActionOptionIndex(p, coop::players::Registry::Get().Local(), nullptr, {}, 0, nullptr);
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost: %s", kHead, why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

void* Slot1Body() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

void HostJudges() {
    std::string a, b;
    int copies0 = -1, own0 = -1, copies = -1, own = -1, count = -1;
    const bool join = Mode() == Arm::Join;
    const bool first = join || (DC::SeenRestOf(W("c1 took "), &a) && std::sscanf(a.c_str(), "%d %d", &copies0, &own0) == 2);
    if (!first || !DC::SeenRestOf(W("c1 end "), &b) || std::sscanf(b.c_str(), "%d %d %d", &copies, &own, &count) != 3)
        return HostEnds(RV::Outcome::Invalid, "the client's lines did not come whole");
    const int here = H::Count(H::Master());
    char why[260];
    if (join) {
        std::snprintf(why, sizeof(why), "the host minted %d and took 1 before slot 1: %d copies there and %d of its own", g_minted, copies, own);
        return HostEnds(copies == g_minted - 1 && own == 0 ? RV::Outcome::Pass : RV::Outcome::Fail, why);
    }
    std::snprintf(why, sizeof(why), "the host minted %d: slot 1 held %d copies and %d of its own; its take made the host's count %d; "
                  "after the host's take slot 1 holds %d and %d, counts host %d slot 1 %d",
                  g_minted, copies0, own0, g_afterClient, copies, own, here, count);
    const bool good = copies0 == g_minted && own0 == 0 && g_afterClient == 1 && copies == g_minted - 2 && own == 0 && here == 2 && count == 2;
    HostEnds(good ? RV::Outcome::Pass : RV::Outcome::Fail, why);
}

void HostTick(coop::net::Session* s) {
    const bool join = Mode() == Arm::Join;
    if (g_step != Step::Done && Expired()) return HostEnds(RV::Outcome::Invalid, "a wait ran past its bound");
    switch (g_step) {
    case Step::Arm: {
        const bool ready = coop::host_world_settle::Settled() && (join || (s->IsSlotWorldReady(1) && DC::SeenHas(W("c1 ready"))));
        void* const body = !ready ? nullptr : join ? coop::players::Registry::Get().Local() : Slot1Body();
        if (!body) return;
        if (!Mint(body, kNearCm, 3)) return HostEnds(RV::Outcome::Invalid, "the host's master or its places could not be made");
        g_minted = static_cast<int>(H::Pumpkins().size());
        UE_LOGI("%shost: %d pumpkins minted", kHead, g_minted);
        return Next(Step::Minted);
    }
    case Step::Minted:
        if (InStep() < kSettleMs) return;
        if (join) {
            if (s->IsSlotWorldReady(1)) return HostEnds(RV::Outcome::Invalid, "slot 1 was in before the host was done");
            if (!TakeNearest()) return HostEnds(RV::Outcome::Invalid, "the host's take did not run");
            return Next(Step::Await);
        }
        Tell("host minted");
        return Next(Step::ClientTook);
    case Step::ClientTook:
        if (DC::SeenHas(W("c1 took "))) Next(Step::HostTook);
        return;
    case Step::HostTook:
        if (InStep() < kSettleMs) return;
        g_afterClient = H::Count(H::Master());
        if (!TakeNearest()) return HostEnds(RV::Outcome::Invalid, "the host's take did not run");
        Tell("host took");
        return Next(Step::Await);
    case Step::Await:
        if (DC::SeenHas(W("c1 end "))) HostJudges();
        return;
    default:
        return;
    }
}

void ClientEnds() {
    const Held h = Look();
    Tell("c1 end " + std::to_string(h.copies) + " " + std::to_string(h.own) + " " + std::to_string(H::Count(H::Master())));
    Next(Step::Done);
}

void ClientTick(uint8_t me) {
    if (me != 1 || !coop::net_pump::HasAnnouncedWorldReady()) return;
    switch (g_step) {
    case Step::Arm:
        if (!Mint(coop::players::Registry::Get().Local(), kFarCm, 1)) {
            UE_LOGW("%sclient: its master or its place could not be made", kHead);   // the host's bound says INVALID
            return Next(Step::Done);
        }
        if (Mode() == Arm::Run) Tell("c1 ready");
        return Next(Mode() == Arm::Run ? Step::Minted : Step::Await);
    case Step::Minted: {
        if (!DC::SeenHas(W("host minted"))) return;
        const Held h = Look();
        const bool ran = TakeNearest();
        UE_LOGI("%sclient: its take ran=%d", kHead, ran ? 1 : 0);
        Tell("c1 took " + std::to_string(h.copies) + " " + std::to_string(h.own));
        return Next(Step::HostTook);
    }
    case Step::HostTook:
        if (DC::SeenHas(W("host took"))) Next(Step::Await);
        return;
    case Step::Await:
        if (InStep() >= kSettleMs) ClientEnds();
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == Arm::Off || !s || !s->running() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else if (s->connected()) ClientTick(coop::players::Registry::Get().LocalPeerId());
}

void OnDisconnect() {
    if (g_step == Step::Done) return;
    g_step = Step::Arm;
    g_stepMs = 0;
    g_afterClient = -1;
}

}  // namespace coop::dev::halloween_drill
