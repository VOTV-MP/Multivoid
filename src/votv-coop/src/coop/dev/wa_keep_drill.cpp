// coop/dev/wa_keep_drill.cpp -- see coop/dev/wa_keep_drill.h.

#include "coop/dev/wa_keep_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "coop/props/prop_snapshot.h"      // IsBracketClosed: a joiner's snapshot is over
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/world_instances.h"

#include <chrono>
#include <cstdint>
#include <cwchar>
#include <string>

namespace coop::dev::wa_keep_drill {
namespace {

namespace EF = coop::event_fire_sync;
namespace OI = ue_wrap::object_index;
using coop::rig_verdict::Outcome;

constexpr const char*    kTag = "wa-keep";
constexpr const wchar_t* kBorgClass = L"rozitBorg_C";
// A bound says INVALID: the host's, from its last client leaving to the next joiner's snapshot; the client's, from its
// join being over to its mirror.
constexpr auto kBound = std::chrono::seconds(240);

enum class Arm : uint8_t { Off, Green, HostKeepOff };
enum class HostPhase : uint8_t { WaitJoin, Fired, Alone, Awaiting, Done };

HostPhase g_host = HostPhase::WaitJoin;
bool      g_armSaid = false;
bool      g_clientDone = false;
std::chrono::steady_clock::time_point g_since{};  // HOST: its last client left; CLIENT: its join was over

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::wa_keep_drill);
        if (v == "green") return Arm::Green;
        if (v == "wa_host_keep_off") return Arm::HostKeepOff;
        return Arm::Off;
    }();
    return arm;
}

const char* ArmName() { return CurrentArm() == Arm::HostKeepOff ? "wa_host_keep_off" : "green"; }

// The rejoined client is a second process of the run: the rig sets the rejoin variable for it alone.
int LifeOf() {
    static const int life = coop::config::ReadEnv("VOTVCOOP_WA_KEEP_DRILL_REJOIN") == "1" ? 2 : 1;
    return life;
}

struct Walk { void* world; int n; };

// The mothership instances live in the running world, read at the snapshot's own event and never per tick.
int LiveBorgs() {
    void* cls = OI::ClassByName(kBorgClass);
    if (!cls) return 0;
    Walk w{ue_wrap::world_identity::CurrentWorld(), 0};
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t index) {
        Walk& walk = *static_cast<Walk*>(ctx);
        if (ue_wrap::world_instances::IsTakeable(obj, index, true, walk.world)) ++walk.n;
    }, &w);
    return w.n;
}

long long SecondsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t).count();
}

void TickHost(coop::net::Session& s) {
    if (g_host == HostPhase::Alone && std::chrono::steady_clock::now() - g_since > kBound) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid, "no client's connect snapshot came %lld s after the last one left",
                               SecondsSince(g_since));
        g_host = HostPhase::Done;
        return;
    }
    if (g_host != HostPhase::WaitJoin) return;
    int slot = -1;
    for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers) && slot < 0; ++i)
        if (s.IsSlotWorldReady(i) && coop::prop_snapshot::IsBracketClosed(i)) slot = i;
    if (slot < 0) return;
    if (!EF::HostFire(EF::FireKind::RunEvent, L"borgRozital", L"None")) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid, "the dev fire of borgRozital was refused");
        g_host = HostPhase::Done;
        return;
    }
    UE_LOGI("wa-keep: [H] arm %s -- slot %d's join is over; borgRozital fired", ArmName(), slot);
    g_host = HostPhase::Fired;
}

void TickClient() {
    if (g_clientDone) return;
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    if (g_since == std::chrono::steady_clock::time_point{}) g_since = std::chrono::steady_clock::now();
    if (std::chrono::steady_clock::now() - g_since > kBound) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid, "no mothership mirror %lld s after this client's join (life %d)",
                               SecondsSince(g_since), LifeOf());
        g_clientDone = true;
    }
}

}  // namespace

bool KeepIsOff() { return CurrentArm() == Arm::HostKeepOff; }

void Tick(coop::net::Session& session) {
    if (CurrentArm() == Arm::Off || !session.running()) return;
    const bool host = session.role() == coop::net::Role::Host;
    if (!g_armSaid) {
        g_armSaid = true;
        UE_LOGI("wa-keep: [%c] armed, arm %s, life %d -- %s", host ? 'H' : 'C', ArmName(), LifeOf(),
                host ? "firing borgRozital once a client's join is over, then judging the next connect snapshot"
                     : "waiting for the host's mothership to arrive as a mirror");
    }
    if (host) TickHost(session); else TickClient();
}

void NoteHostAlone() {
    if (CurrentArm() == Arm::Off || g_host != HostPhase::Fired) return;
    g_host = HostPhase::Alone;
    g_since = std::chrono::steady_clock::now();
    UE_LOGI("wa-keep: [H] the last client left; the next connect snapshot is judged");
}

void NoteConnectSnapshot(int slot, int sent, std::size_t elements) {
    if (g_host != HostPhase::Alone) return;
    const int borgs = LiveBorgs();
    if (borgs == 0) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid, "the mothership was gone before the rejoin, so the snapshot has "
                               "nothing to carry (%zu tracked element(s))", elements);
        g_host = HostPhase::Done;
        return;
    }
    if (sent < 1) {
        coop::rig_verdict::Say(kTag, Outcome::Fail, "arm %s: the connect snapshot for slot %d sent no world actor "
                               "(%zu tracked element(s)) while %d rozitBorg_C live", ArmName(), slot, elements, borgs);
        g_host = HostPhase::Done;
        return;
    }
    UE_LOGI("wa-keep: [H] arm %s: the connect snapshot for slot %d sent %d world actor(s) of %zu tracked, %d rozitBorg_C "
            "live; the rejoiner's mirror is awaited", ArmName(), slot, sent, elements, borgs);
    g_host = HostPhase::Awaiting;
}

void NoteMirrorMaterialized(const wchar_t* className) {
    if (CurrentArm() == Arm::Off || g_clientDone || !className || std::wcscmp(className, kBorgClass) != 0) return;
    g_clientDone = true;
    if (LifeOf() == 1) {
        UE_LOGI("wa-keep: LIFE1 DONE -- the host's mothership is a mirror here; the rig kills this client");
        return;
    }
    coop::rig_verdict::Say(kTag, Outcome::Pass, "arm %s: the lone rejoiner's mirror of the host's mothership is "
                           "materialized", ArmName());
}

}  // namespace coop::dev::wa_keep_drill
