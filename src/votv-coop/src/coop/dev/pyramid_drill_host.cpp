// coop/dev/pyramid_drill_host.cpp -- the host's steps of the pyramid drill: it forces the night and the pyramid event once the
// client says its watches stand, rings every live killerwisp around the pyramid whenever the pyramid's seeWisps picks none,
// says the gather when the wisp's gather ran, and prints its verdict after the client's word; see coop/dev/pyramid_drill.h.
// The log, chat and verdict are pyramid_drill.cpp.
//
// The wisps are NPCs, not players, so the director's rule (a drill moves a player with the director) does not apply: each is
// put on a 150 m ring, outside the native arrive radius, so that the pyramid walks to it and its reached-check gathers.

#include "pyramid_drill_detail.h"

#include "coop/creatures/piramid_sync.h"
#include "coop/dev/event_force.h"
#include "coop/dev/set_clock.h"
#include "coop/element/element.h"
#include "coop/element/mirror_managers.h"
#include "coop/element/npc.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <string>
#include <vector>

namespace coop::dev::pyramid_drill::detail {

namespace EF = coop::dev::event_force;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace PS = coop::piramid_sync;

namespace {

enum class HS { Start, WaitBox, WaitBirth, WaitGather, WaitClient };
HS g_h = HS::Start;

constexpr int kTagSee = 0x50594453;        // 'PYDS'
constexpr float kRingRadius = 15000.0f;    // 150 m: past the native arrive radius (10000), a short march

bool g_watched = false;
bool g_born = false;       // the pyramid's first seeWisps ran: it exists and its brain is ticking
int  g_ringings = 0;       // times the wisps were put on the ring
R::InstanceOffset g_wispTarget{L"wispTarget"};

void HGo(HS s) {
    g_h = s;
    Go();
}

// Every live killerwisp onto a ring around `pyramid`, four azimuths, so at least one sits in the front hemisphere the
// pyramid's scan reads.
void RingWisps(void* pyramid) {
    ue_wrap::FVector pl{};
    if (!E::TryGetActorLocation(pyramid, pl)) return;
    std::vector<coop::element::Npc*> wisps;
    coop::element::NpcMirrors().Snapshot(wisps);
    int ringed = 0;
    for (auto* el : wisps) {
        if (!el || el->GetTypeName() != "killerwisp_C") continue;
        void* w = el->GetActor();
        if (!w || !R::IsLiveByIndex(w, el->GetInternalIdx())) continue;
        const float az = static_cast<float>(ringed % 4) * 1.5707963f;
        E::TeleportTo(w, ue_wrap::FVector{pl.X + kRingRadius * std::cos(az), pl.Y + kRingRadius * std::sin(az), pl.Z},
                      ue_wrap::FRotator{0.f, 0.f, 0.f});
        ++ringed;
    }
    ++g_ringings;
    Fact("ring %d: %d killerwisp(s) put %.0f uu around the pyramid at (%.0f,%.0f,%.0f)", g_ringings, ringed,
         static_cast<double>(kRingRadius), static_cast<double>(pl.X), static_cast<double>(pl.Y),
         static_cast<double>(pl.Z));
}

// The pyramid's seeWisps ran (a timer, once a second): the first one says the pyramid is born; one that left it with no
// target rings the wisps again, since the ones before wandered or the pyramid walked on.
void OnSeeWispsPost(const sg::Call& c) {
    if (!coop::roster::LocalIsHost() || Ended() || !c.object) return;
    g_born = true;
    const int32_t off = g_wispTarget.Of(c.object);
    if (off < 0) return Invalid("the pyramid declares no wispTarget");
    if (*reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(c.object) + off)) return;  // it picked one
    RingWisps(c.object);
}

bool Watch() {
    if (!g_watched) g_watched = sg::WatchName(PS::BrainRow(0), kTagSee, nullptr, &OnSeeWispsPost);
    sg::ResolvePendingNames();
    return g_watched && sg::NameWatchLive(PS::BrainRow(0), kTagSee);
}

// The client says its word: a FAIL ends the host's run with the client's reason.
bool ClientFailed() {
    std::string why;
    if (!Rest("c-fail ", &why)) return false;
    Fail("the client says: %s", why.c_str());
    return true;
}

// The client's INVALID ends the host's run too: its own bound ran out, and the host's wait would only be dead time.
bool ClientInvalid() {
    std::string why;
    if (!Rest("c-invalid ", &why)) return false;
    Invalid(("the client says INVALID: " + why).c_str());
    return true;
}

void HostStep(coop::net::Session& s) {
    if (g_h != HS::Start && (ClientFailed() || ClientInvalid())) return;
    switch (g_h) {
    case HS::Start:
        if (!HostMayStart(s) || !Seen("c-ready") || !Watch()) return;
        Fact("the client's watches stand and its world is ready: forcing the night and the pyramid event");
        HGo(HS::WaitBox);
        return;
    case HS::WaitBox: {
        EF::RequestRefresh();
        if (!EF::StatusFor("piramid").resolved) {
            Late("the piramid event's trigger box never resolved");
            return;
        }
        coop::dev::set_clock::SetTimeFraction(0.95f);  // night, so the killerwisps live
        if (!EF::ForceNow("piramid")) return Invalid("the event force was refused (the dev gate, or no trigger volume in the world)");
        HGo(HS::WaitBirth);
        return;
    }
    case HS::WaitBirth:
        if (!g_born) {
            Late("no pyramid was born");
            return;
        }
        Fact("the pyramid is born (its first seeWisps ran)");
        HGo(HS::WaitGather);
        return;
    case HS::WaitGather: {
        const PS::DrillReads r = PS::ReadForDrill();
        if (r.gatherSeen < 1) {
            Late("no gather ran within the bound after the wisps were ringed", kGatherBoundMs);
            return;
        }
        Fact("the wisp's gather ran (watch saw %d, relayed %d)", r.gatherSeen, r.relayed);
        Say("h-gathered " + std::to_string(r.relayed));  // the sends, so the client knows what to wait for
        HGo(HS::WaitClient);
        return;
    }
    case HS::WaitClient: {
        if (!Seen("c-pass")) {
            Late("the client never said its word", kHostWaitClientMs);
            return;
        }
        const PS::DrillReads r = PS::ReadForDrill();
        if (r.relayed < 1) return Fail("the client passed but the host's gather watch sent nothing");
        Pass("the host's gather watch relayed it and the client applied it");
        return;
    }
    }
}

}  // namespace

void HostTick(coop::net::Session& s) { HostStep(s); }

void ResetHost() {
    g_h = HS::Start;
    g_born = false;
    g_ringings = 0;
}

}  // namespace coop::dev::pyramid_drill::detail
