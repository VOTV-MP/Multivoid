// coop/dev/puppet_gravgun_drill.cpp -- see coop/dev/puppet_gravgun_drill.h.

#include "coop/dev/puppet_gravgun_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>

namespace coop::dev::puppet_gravgun_drill {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace RV = coop::rig_verdict;

UE_FACT_FN(kRowTick, "dev.puppet_gravgun_drill", L"comp_gravitygun_C", L"ReceiveTick", Declared);
constexpr int kTag = 0x50475244;   // 'PGRD'
constexpr unsigned kEnough = 5;    // refused puppet ticks that settle the PASS

std::atomic<unsigned> g_seen{0};   // a puppet's component entered its tick (the lane may have refused it)
std::atomic<unsigned> g_ran{0};    // its tick ran
std::atomic<unsigned> g_localRan{0};   // this machine's own player's component's tick ran: the refusal leaves it alone
bool g_watched = false;
bool g_ended = false;

bool IsPuppetsComponent(const sg::Call& call) {
    if (call.tag != kTag || !call.object) return false;
    void* const owner = R::OuterOf(call.object);
    return owner && coop::players::Registry::Get().IsPuppet(owner);
}

sg::Verdict OnPre(const sg::Call& call) {
    if (IsPuppetsComponent(call)) g_seen.fetch_add(1, std::memory_order_relaxed);
    return sg::Verdict::Run;   // the lane's watch decides; this one only counts
}

void OnPost(const sg::Call& call) {
    if (IsPuppetsComponent(call)) g_ran.fetch_add(1, std::memory_order_relaxed);
    else if (call.tag == kTag && call.object && R::OuterOf(call.object) == coop::players::Registry::Get().Local())
        g_localRan.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool s_on = coop::config::ResolveFlag(coop::config_registry::rows::puppet_gravgun_drill);
    if (!s_on || g_ended || !session || !session->running()) return;
    if (!g_watched) {
        g_watched = sg::WatchName(kRowTick, kTag, &OnPre, &OnPost);
        if (g_watched) UE_LOGI("[PUPPET-GRAVGUN-DRILL] the gravity gun component's tick is watched by the drill");
        return;
    }
    const unsigned ran = g_ran.load(std::memory_order_relaxed);
    const unsigned seen = g_seen.load(std::memory_order_relaxed);
    if (ran > 0) {
        g_ended = true;
        RV::Say("puppet-gravgun", RV::Outcome::Fail, "a puppet's gravity gun component ran its tick here (%u of %u entries ran)", ran, seen);
    } else if (seen >= kEnough && g_localRan.load(std::memory_order_relaxed) >= kEnough) {
        g_ended = true;
        RV::Say("puppet-gravgun", RV::Outcome::Pass, "%u ticks of a puppet's gravity gun component were refused here and none ran, while this player's own ran %u", seen,
                g_localRan.load(std::memory_order_relaxed));
    }
}

}  // namespace coop::dev::puppet_gravgun_drill
