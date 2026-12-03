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

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/jellyfish_path.h"

#include <chrono>
#include <cstdint>
#include <cwchar>
#include <string>

namespace coop::dev::wa_keep_drill {
namespace {

namespace JP = ue_wrap::jellyfish_path;
using coop::rig_verdict::Outcome;

constexpr const char*    kTag = "wa-keep";
constexpr const wchar_t* kFishClass = L"jellyfish_C";
// A bound says INVALID: the host's, from its last client leaving to the next joiner's snapshot; the client's, from its
// join being over to its mirror.
constexpr auto kBound = std::chrono::seconds(240);
// The host's word to the client that it has judged FAIL or INVALID: the client's wait ends on it, not on kBound. The
// client reads it this often.
constexpr const char* kHostSaidSignal = "wa-keep-host-said";
constexpr auto kPeekEvery = std::chrono::milliseconds(250);
namespace PS = harness::autotest::peer_signal;

enum class Arm : uint8_t { Off, Green };
enum class HostPhase : uint8_t { WaitJoin, Fired, Alone, Awaiting, Done };

HostPhase g_host = HostPhase::WaitJoin;
bool      g_armSaid = false;
bool      g_clientDone = false;
std::chrono::steady_clock::time_point g_since{};  // HOST: its last client left; CLIENT: its join was over
std::chrono::steady_clock::time_point g_nextPeek{};

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::wa_keep_drill);
        if (v == "green") return Arm::Green;
        return Arm::Off;
    }();
    return arm;
}

// The row names no red of its own: the dispatcher's host_alone_wipe is every host-keeps row's red, and the lines say so.
const char* ArmName() {
    static const bool wipe = coop::config::ResolveFlag(::coop::config_registry::rows::host_alone_wipe);
    return wipe ? "green+host_alone_wipe" : "green";
}

// The rejoined client is a second process of the run: the rig sets the rejoin variable for it alone.
int LifeOf() {
    static const int life = coop::config::ReadEnv("VOTVCOOP_WA_KEEP_DRILL_REJOIN") == "1" ? 2 : 1;
    return life;
}

// The live fish of the running world, read at the snapshot's own event and never per tick.
int LiveFish() { return JP::ForEachFish(nullptr, nullptr); }

// The host's FAIL or INVALID: said to the rig, and left for the client to read.
template <class... Args>
void HostSays(Outcome o, const char* fmt, Args... args) {
    coop::rig_verdict::Say(kTag, o, fmt, args...);
    PS::Mark(kHostSaidSignal, o == Outcome::Fail ? "FAIL" : "INVALID");
}

long long SecondsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t).count();
}

void TickHost(coop::net::Session& s) {
    if (g_host == HostPhase::Alone && std::chrono::steady_clock::now() - g_since > kBound) {
        HostSays(Outcome::Invalid, "no client's connect snapshot came %lld s after the last one left",
                  SecondsSince(g_since));
        g_host = HostPhase::Done;
        return;
    }
    if (g_host != HostPhase::WaitJoin) return;
    int slot = -1;
    for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers) && slot < 0; ++i)
        if (s.IsSlotWorldReady(i) && coop::prop_snapshot::IsBracketClosed(i)) slot = i;
    if (slot < 0 || !JP::Path()) return;  // the path is loaded with the level
    // The path's own spawn, as the 18:00 roll calls it: the world-actor lane tracks each of its seven fish.
    bool active = false;
    if (!JP::CallSpawn() || !JP::ReadActive(active) || !active) {
        HostSays(Outcome::Invalid, "the jellyfish path's spawn did not leave a run active");
        g_host = HostPhase::Done;
        return;
    }
    UE_LOGI("wa-keep: [H] arm %s -- slot %d's join is over; the jellyfish path's spawn ran, the run is active",
            ArmName(), slot);
    g_host = HostPhase::Fired;
}

void TickClient() {
    if (g_clientDone) return;
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    const auto now = std::chrono::steady_clock::now();
    if (g_since == std::chrono::steady_clock::time_point{}) g_since = now;
    if (now >= g_nextPeek) {
        g_nextPeek = now + kPeekEvery;
        std::string said;
        if (PS::Peek(kHostSaidSignal, said)) {
            UE_LOGI("wa-keep: [C] the host judged %s -- this client's wait ends (life %d)", said.c_str(), LifeOf());
            g_clientDone = true;
            return;
        }
    }
    if (now - g_since > kBound) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid, "no jellyfish mirror %lld s after this client's join (life %d)",
                               SecondsSince(g_since), LifeOf());
        g_clientDone = true;
    }
}

}  // namespace

void Init() {
    if (CurrentArm() == Arm::Off) return;
    if (!PS::Begin(kTag)) g_host = HostPhase::Done;  // says its own INVALID line: VOTVCOOP_CAN_DIR is the peers' shared folder
    else UE_LOGI("wa-keep: signal clock started, dir='%s'", PS::Dir().c_str());
}

void Tick(coop::net::Session& session) {
    if (CurrentArm() == Arm::Off || !session.running()) return;
    const bool host = session.role() == coop::net::Role::Host;
    if (!g_armSaid) {
        g_armSaid = true;
        UE_LOGI("wa-keep: [%c] armed, arm %s, life %d -- %s", host ? 'H' : 'C', ArmName(), LifeOf(),
                host ? "spawning the jellyfish once a client's join is over, then judging the next connect snapshot"
                     : "waiting for the host's jellyfish to arrive as mirrors");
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
    const int fish = LiveFish();
    if (fish == 0) {
        HostSays(Outcome::Invalid, "the jellyfish run ended before the rejoin, so the snapshot has "
                  "nothing to carry (%zu tracked element(s))", elements);
        g_host = HostPhase::Done;
        return;
    }
    if (sent < 1) {
        HostSays(Outcome::Fail, "arm %s: the connect snapshot for slot %d sent no world actor "
                  "(%zu tracked element(s)) while %d jellyfish live", ArmName(), slot, elements, fish);
        g_host = HostPhase::Done;
        return;
    }
    UE_LOGI("wa-keep: [H] arm %s: the connect snapshot for slot %d sent %d world actor(s) of %zu tracked, %d jellyfish "
            "live; the rejoiner's mirror is awaited", ArmName(), slot, sent, elements, fish);
    g_host = HostPhase::Awaiting;
}

void NoteMirrorMaterialized(const wchar_t* className) {
    if (CurrentArm() == Arm::Off || g_clientDone || !className || std::wcscmp(className, kFishClass) != 0) return;
    g_clientDone = true;
    if (LifeOf() == 1) {
        UE_LOGI("wa-keep: LIFE1 DONE -- the host's jellyfish are mirrors here; the rig kills this client");
        return;
    }
    coop::rig_verdict::Say(kTag, Outcome::Pass, "arm %s: the lone rejoiner's mirror of the host's jellyfish is "
                           "materialized", ArmName());
}

}  // namespace coop::dev::wa_keep_drill
