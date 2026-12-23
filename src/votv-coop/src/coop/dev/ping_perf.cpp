// coop/dev/ping_perf.cpp -- see coop/dev/ping_perf.h.

#include "coop/dev/ping_perf.h"

#include "ping_drill_detail.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace coop::dev::ping_perf {
namespace {

namespace RV = coop::rig_verdict;
namespace DC = coop::dev::drill_chat;
namespace PD = coop::dev::ping_drill::detail;

constexpr const char* kActive = "ping-perf active";
constexpr const char* kClientDone = "ping-perf client done ";   // then the client's count of marks
constexpr int kIdlePeriods = 6;   // cooldowns with no mark before the pings start
constexpr int kPings = 6;         // from each player, one a cooldown

enum Role { kNone, kHost, kClient };
enum class Step { Wait, Idle, Active, WaitClient, Done };

std::atomic<int> g_role{kNone};
Step     g_step = Step::Wait;
uint64_t g_stepMs = 0;
int      g_pings = 0;
int      g_marked = 0;       // this player's pings that became marks
bool     g_markUp = false;   // his mark stood at the last tick

bool Armed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::ping_perf);
    return s;
}

const char* RoleName() { return g_role.load(std::memory_order_acquire) == kHost ? "host" : "client"; }

void Go(Step s, const char* word) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    if (word) UE_LOGI("[PING-PERF] %s: %s", RoleName(), word);
}

// A mark of this player's that was not there at the last tick. A mark ends before the cooldown lets the next ping go.
void CountMark() {
    float at[3] = {};
    const bool up = coop::ping::LiveAt(coop::players::Registry::Get().LocalPeerId(), at);
    if (up && !g_markUp) ++g_marked;
    g_markUp = up;
}

// True, with the verdict said, when `who`'s pings did not all become marks: the run measured less than it says.
bool TooFew(const char* who, int marked) {
    if (marked >= kPings) return false;
    RV::Say("ping_perf", RV::Outcome::Invalid, "%s: %d of %d pings became marks", who, marked, kPings);
    return true;
}

// One ping a cooldown until this player has asked kPings times and the last one's mark has ended.
bool PingsDone() {
    if (::GetTickCount64() - PD::g_lastAskMs < PD::kBetweenPingsMs) return false;
    if (g_pings >= kPings) return true;
    PD::AimDown(0.f);
    coop::ping::Ask();
    PD::g_lastAskMs = ::GetTickCount64();
    ++g_pings;
    return false;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!Armed() || g_step == Step::Done) return;
    const int role = g_role.load(std::memory_order_acquire);
    if (role == kNone || !session || !coop::players::Registry::Get().Local()) return;
    const bool host = role == kHost;
    switch (g_step) {
    case Step::Wait:
        DC::SeenHas(host ? kClientDone : kActive);   // the chat is recorded from the first read on
        if (host && session->IsSlotWorldReady(1)) Go(Step::Idle, "idle");
        else if (!host && session->connected()) Go(Step::Idle, "idle");
        return;
    case Step::Idle:
        if (host) {
            if (::GetTickCount64() - g_stepMs < kIdlePeriods * PD::kBetweenPingsMs) return;
            DC::Say(kActive);
            Go(Step::Active, "active");
        } else if (DC::SeenHas(kActive)) {
            Go(Step::Active, "active");
        }
        return;
    case Step::Active:
        CountMark();
        if (!PingsDone()) return;
        if (host) {
            Go(TooFew("host", g_marked) ? Step::Done : Step::WaitClient, "done");
        } else {
            UE_LOGI("[PING-PERF] client: %d of %d pings became marks", g_marked, kPings);
            DC::Say(kClientDone + std::to_string(g_marked));
            Go(Step::Done, "done");
        }
        return;
    case Step::WaitClient: {
        std::string marked;
        if (!DC::SeenRestOf(kClientDone, &marked)) return;
        if (!TooFew("client", std::atoi(marked.c_str())))
            RV::Say("ping_perf", RV::Outcome::Pass, "measured: read the perf lines' ping and pingDraw buckets");
        Go(Step::Done, nullptr);
        return;
    }
    case Step::Done:
        return;
    }
}

void OnMilestone(const char* milestone) {
    if (!Armed()) return;
    if (std::strcmp(milestone, "hosting") == 0) g_role.store(kHost, std::memory_order_release);
    else if (std::strcmp(milestone, "joined") == 0) g_role.store(kClient, std::memory_order_release);
}

}  // namespace coop::dev::ping_perf
