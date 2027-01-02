// coop/dev/wasp_drill.cpp -- see coop/dev/wasp_drill.h.

#include "coop/dev/wasp_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/wasp_hunt.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace coop::dev::wasp_drill {
namespace {

namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowHurt, "wasp_drill", nullptr, L"Add Player Damage", AnyClass);
constexpr int kTagHurt = 0x57535001;  // 'WSP' 1

constexpr const char* kVerdict = "wasp";
constexpr const char* kHead = "[WASP-DRILL] ";
constexpr int kGuest = 1;
constexpr uint64_t kJoinMs = 600000;
constexpr uint64_t kBoundMs = 120000;
constexpr uint64_t kRestMs = 3000;
constexpr float kNestCm = 600.f;     // where the nest is laid, from the guest
constexpr float kLookCm = 5000.f;    // the nest's own reach
constexpr float kStingCm = 300.f;    // the swarm's sphere
constexpr uint32_t kLooksWanted = 2;
constexpr int kEndedWanted = 6;      // how many swarms are judged together: a swarm wobbles at random, so one alone proves nothing
constexpr int kCameWanted = 4;       // of those, how many must have come
constexpr float kCameCm = 200.f;
constexpr int kLivedWanted = 3;
constexpr uint64_t kShortMs = 700;   // how much sooner than the host's a copy may end: the class's own life is a second less
constexpr int kNearWanted = 40;
constexpr ue_wrap::FVector kHostStand{-37695.f, 69978.f, 6420.f};  // the KPP gate

enum class Step : uint8_t { Join, Third, Lay, Wake, Hunt, Done };
Step g_step = Step::Join;
uint64_t g_stepMs = 0;
ue_wrap::CachedObjRef g_nest;
uint32_t g_stings = 0;  // GUEST: hurts a swarm of this machine ran on this machine's player
bool g_ready = false, g_told = false, g_toldLife = false, g_watched = false;

// The swarms met so far on this machine, each with the nearest it came to `watched`.
struct Swarm {
    ue_wrap::CachedObjRef ref;
    void* actor;
    float nearest;
    uint64_t bornMs;
    bool judged;  // born under the drill's eye: one that stood before the nest was woken was met part way
};
std::vector<Swarm> g_swarms;
int g_cameOf = -1;  // HOST: how many of the first kEndedWanted came
int g_born = 0, g_ended = 0, g_endedNear = 0;
int g_judged = 0, g_came = 0;   // the judged swarms that ended, and those of them that came within kCameCm
std::vector<uint64_t> g_lives;  // how long each judged one lived, shortest first

const std::string& Mode() {
    static const std::string m = coop::config::ResolveEnum(::coop::config_registry::rows::wasp_drill);
    return m;
}

uint64_t Now() { return ::GetTickCount64(); }
void Next(Step s) { g_step = s; g_stepMs = Now(); }
void* Me() { return coop::players::Registry::Get().Local(); }

void* GuestBody() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->valid() && rp->HasPose() ? rp->GetActor() : nullptr;
}

// Below 0 when either does not read.
float Apart(void* a, void* b) {
    ue_wrap::FVector p{}, q{};
    if (!a || !b || !E::TryGetActorLocation(a, p) || !E::TryGetActorLocation(b, q)) return -1.f;
    return std::sqrt((p.X - q.X) * (p.X - q.X) + (p.Y - q.Y) * (p.Y - q.Y) + (p.Z - q.Z) * (p.Z - q.Z));
}

// Each frame: the swarms that stand, how near each came to `body`, and those that ended since.
void ReadSwarms(void* body, bool judge = true) {
    std::vector<void*> live;
    if (void* const cls = ue_wrap::object_index::ClassByName(L"waspSwarm_C"))
        ue_wrap::object_index::ForEachInstanceOfKind(
            cls,
            [](void* ctx, void* obj, int32_t) {
                if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__"))
                    static_cast<std::vector<void*>*>(ctx)->push_back(obj);
            },
            &live);
    for (auto it = g_swarms.begin(); it != g_swarms.end();) {
        if (it->ref.Alive()) { ++it; continue; }
        ++g_ended;
        const uint64_t lived = Now() - it->bornMs;
        if (it->judged) {
            ++g_judged;
            if (it->nearest >= 0.f && it->nearest <= kCameCm) ++g_came;
            g_lives.insert(std::upper_bound(g_lives.begin(), g_lives.end(), lived), lived);
        }
        if (it->nearest >= 0.f && it->nearest <= kStingCm) ++g_endedNear;
        UE_LOGI("%sswarm ended after %llu ms, nearest %.0f cm from guest %d (%d ended)", kHead,
                static_cast<unsigned long long>(lived), static_cast<double>(it->nearest), kGuest, g_ended);
        it = g_swarms.erase(it);
    }
    for (void* actor : live) {
        Swarm* s = nullptr;
        for (Swarm& k : g_swarms)
            if (k.actor == actor) s = &k;
        if (!s) {
            g_swarms.push_back(Swarm{{}, actor, -1.f, Now(), judge});
            s = &g_swarms.back();
            s->ref.Set(actor);
            ++g_born;
        }
        const float d = Apart(actor, body);
        if (d >= 0.f && (s->nearest < 0.f || d < s->nearest)) s->nearest = d;
    }
}

void End(RV::Outcome o, const std::string& why) {
    if (void* const nest = g_nest.Get()) E::DestroyActor(nest);
    RV::Say(kVerdict, o, "%s", why.c_str());
    Next(Step::Done);
}

bool LayNest() {
    void* const body = GuestBody();
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_waspnest.prop_waspnest_C");
    ue_wrap::FVector at{};
    if (!body || !cls || !E::TryGetActorLocation(body, at)) return false;
    const ue_wrap::FVector f = E::GetActorForwardVector(body);
    void* const nest = E::SpawnActor(cls, {at.X + f.X * kNestCm, at.Y + f.Y * kNestCm, at.Z + 60.f});
    if (!nest) return false;
    g_nest.Set(nest);
    return true;
}

void Hunt() {
    void* const nest = g_nest.Get();
    void* const body = GuestBody();
    if (!nest) return End(RV::Outcome::Invalid, "the nest was gone");
    if (!body) return End(RV::Outcome::Invalid, "guest 1 has no body");
    const float guest = Apart(nest, body), host = Apart(nest, Me());
    if (guest < 0.f || guest >= kLookCm || host <= kLookCm)
        return End(RV::Outcome::Invalid, "the guest is not by the nest, or the host is");
    ReadSwarms(body);
    const uint32_t looks = coop::wasp_hunt::DevLooks();
    // A look bears its swarm in the same body, so a look counted before this tick has its swarm standing in it.
    if (looks >= kLooksWanted && g_born == 0)
        return End(RV::Outcome::Fail, "the nest looked twice with a guest beside it and bore no swarm");
    if (g_judged < kEndedWanted) return;
    if (g_cameOf < 0) g_cameOf = g_came;
    if (g_cameOf < kCameWanted)
        return End(RV::Outcome::Fail, std::to_string(g_cameOf) + " of the first " + std::to_string(kEndedWanted) +
                                          " swarms came to the guest beside the nest");
    std::string life, said;
    if (!DC::SeenRestOf(std::string(kHead) + "g1 lived ", &life)) return;
    const uint64_t copyMs = std::strtoull(life.c_str(), nullptr, 10);
    if (copyMs + kShortMs < g_lives.front()) {
        char b[120];
        std::snprintf(b, sizeof(b), "a guest's copy of a swarm lived %llu ms, the host's shortest %llu",
                      static_cast<unsigned long long>(copyMs), static_cast<unsigned long long>(g_lives.front()));
        return End(RV::Outcome::Fail, b);
    }
    if (DC::SeenRestOf(std::string(kHead) + "g1 end ", &said)) {
        if (said.rfind("unstung", 0) == 0) return End(RV::Outcome::Fail, "the swarms came to guest 1 and none stung it");
        if (said.rfind("stung", 0) == 0) {
            char b[240];
            std::snprintf(b, sizeof(b), "%u look(s), %d swarm(s), the nest %.0f cm from guest 1 and %.0f from the host; %d of "
                          "%d came; a copy lived %llu ms, the host's shortest %llu; guest 1 %s",
                          looks, g_born, static_cast<double>(guest), static_cast<double>(host),
                          g_cameOf, kEndedWanted, static_cast<unsigned long long>(copyMs),
                          static_cast<unsigned long long>(g_lives.front()), said.c_str());
            return End(RV::Outcome::Pass, b);
        }
    }
}

void HostTick(coop::net::Session& s) {
    const uint64_t in = Now() - g_stepMs;
    if (in > (g_step == Step::Join || g_step == Step::Third ? kJoinMs : kBoundMs)) {
        static constexpr const char* kWaits[] = {"guest 1 never got ready", "guest 2 never came in", "the nest was never laid",
                                                 "the nest was never woken", "the hunt never ended"};
        return End(RV::Outcome::Invalid, kWaits[static_cast<int>(g_step)]);
    }
    switch (g_step) {
    case Step::Join:
        if (!coop::host_world_settle::Settled() || !s.IsSlotWorldReady(kGuest) || !GuestBody() ||
            !DC::SeenHas(std::string(kHead) + "ready 1"))
            return;
        // Gone before a second guest joins, which comes in beside the host.
        if (!E::TeleportTo(Me(), kHostStand, ue_wrap::FRotator{}))
            return End(RV::Outcome::Invalid, "the host could not go to its stand");
        return Next(Step::Third);
    case Step::Third:
        if (in >= kRestMs && (Mode() != "three" || s.IsSlotWorldReady(2))) Next(Step::Lay);
        return;
    case Step::Lay:
        if (LayNest()) Next(Step::Wake);
        return;
    case Step::Wake: {
        if (in < kRestMs) return;
        void* const nest = g_nest.Get();
        ue_wrap::ParamFrame f(nest ? R::FindDispatchFunctionCached(R::ClassOf(nest), L"hitted") : nullptr);
        coop::wasp_hunt::DevCountLooksOf(nest);
        ReadSwarms(GuestBody(), /*judge=*/false);  // a nest that landed hard is awake already
        g_born = 0;
        if (!f.valid() || !ue_wrap::Call(nest, f)) return End(RV::Outcome::Invalid, "the nest's `hitted` did not run");
        UE_LOGI("%shost: the nest is woken, %.0f cm from guest 1, %.0f cm from the host", kHead,
                static_cast<double>(Apart(nest, GuestBody())), static_cast<double>(Apart(nest, Me())));
        return Next(Step::Hunt);
    }
    case Step::Hunt:
        return Hunt();
    default:
        return;
    }
}

sg::Verdict OnHurtPre(const sg::Call& c) {
    if (c.object && coop::players::Registry::Get().IsLocal(c.object) && c.callerObject &&
        R::NameEquals(R::NameOf(R::ClassOf(c.callerObject)), L"waspSwarm_C"))
        ++g_stings;
    return sg::Verdict::Run;
}

void GuestTick() {
    if (!coop::net_pump::HasAnnouncedWorldReady()) return;
    if (coop::players::Registry::Get().LocalPeerId() != kGuest) return;  // the second guest only stands by
    if (!g_watched) g_watched = sg::WatchName(kRowHurt, kTagHurt, &OnHurtPre, nullptr);
    if (!g_watched) return;
    if (!g_ready) {
        g_ready = true;
        DC::Say(std::string(kHead) + "ready 1");
    }
    if (g_told && g_toldLife) return;
    ReadSwarms(Me());
    if (!g_toldLife && g_judged >= kLivedWanted) {
        g_toldLife = true;
        DC::Say(std::string(kHead) + "g1 lived " + std::to_string(g_lives[g_lives.size() / 2]));
    }
    if (g_told) return;
    if (!g_stings && g_endedNear < kNearWanted) return;
    g_told = true;
    DC::Say(std::string(kHead) + (g_stings ? "g1 end stung after " + std::to_string(g_born) + " cop" + (g_born == 1 ? "y" : "ies")
                                           : "g1 end unstung"));
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (Mode() == "off" || !s || !s->running() || !s->connected() || g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = Now();
    if (s->role() == coop::net::Role::Host) HostTick(*s);
    else GuestTick();
}

void OnDisconnect() {
    if (void* const nest = g_nest.Get()) E::DestroyActor(nest);
    g_nest.Reset();
    coop::wasp_hunt::DevCountLooksOf(nullptr);
    g_swarms.clear();
    g_step = Step::Join;
    g_stepMs = 0;
    g_born = g_ended = g_endedNear = 0;
    g_stings = 0;
    g_judged = g_came = 0;
    g_cameOf = -1;
    g_lives.clear();
    g_ready = g_told = g_toldLife = false;
}

}  // namespace coop::dev::wasp_drill
