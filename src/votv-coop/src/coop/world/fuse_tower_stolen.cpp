// coop/world/fuse_tower_stolen.cpp -- see coop/world/fuse_tower_stolen.h.

#include "coop/world/fuse_tower_stolen.h"

#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>

namespace coop::fuse_tower_stolen {
namespace {

namespace sg = ue_wrap::script_gate;

// A client's own hourly ticker never spawns the event (radiotowerPoof_C), and the host's row carries the tower's hidden
// state, which a client applies (fuse_tower_kind's RadioApply).
UE_FACT_FN(kRowTowerPoof, "fuse_tower_stolen", L"mainGamemode_C", L"ticker_radiotowerPoof", Declared);
constexpr int kTowerPoofTag = 0x5254504F;  // 'RTPO'
uint32_t g_poofsRefused = 0;
std::atomic<coop::net::Session*> g_session{nullptr};
bool g_registered = false;

bool IsClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == coop::net::Role::Client;
}

sg::Verdict OnPoofPre(const sg::Call& call) {
    if (!IsClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    if (++g_poofsRefused == 1)
        UE_LOGI("fuse_tower: this client refuses its own stolen radio tower -- the host's tower is the author");
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_registered) return;
    g_registered = true;
    if (!sg::WatchName(kRowTowerPoof, kTowerPoofTag, &OnPoofPre, nullptr))
        UE_LOGE("fuse_tower: the script-body gate refused the watch on the stolen radio tower -- it stays each peer's own");
}

}  // namespace coop::fuse_tower_stolen
