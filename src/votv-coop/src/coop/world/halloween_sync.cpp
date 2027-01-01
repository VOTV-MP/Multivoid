// coop/world/halloween_sync.cpp -- see coop/world/halloween_sync.h.
//
// 0.9.0n halloweenMaster_C: addPumpkin adds one to `pumpkins`; under 13 it hints "{a}/13 pumpkins collected" and plays the
// laugh, and from 13 it spawns zombieHordeController_C, howls and grants halloween13_pt1. prop_spookyPumpkin writes the
// field one higher itself and then calls the master's check, which marks 13 as done.

#include "coop/world/halloween_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/halloween.h"

#include <atomic>
#include <cmath>

namespace coop::halloween_sync {
namespace {

namespace H  = ue_wrap::halloween;
namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowAddPumpkin, "halloween_sync", L"halloweenMaster_C", L"addPumpkin", Declared);
UE_FACT_FN(kRowCheck, "halloween_sync", L"halloweenMaster_C", L"check", Declared);
constexpr int kTagAdd = 0x484C5741;    // 'HLWA'
constexpr int kTagCheck = 0x484C5743;  // 'HLWC'
constexpr float kCountMax = 1000.f;

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_held = false;       // [dev] a drill's hold on the send
bool g_saidNoMaster = false;
uint32_t g_fired = 0;      // [dev] the host's count changes with a guest connected
Counts g_counts;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// The host's count, to every client, or to the one `slot`.
void Send(N::Session& s, int32_t count, bool said, int slot) {
    N::EventCuePayload p{};
    p.cueId = kCuePumpkins;
    p.x = static_cast<float>(count);
    p.y = said ? 1.f : 0.f;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("halloween_sync: HOST %d pumpkin(s), %s, slot %d, sent=%d", static_cast<int>(count), said ? "said" : "quiet",
            slot, ok ? 1 : 0);
}

void OnCountPost(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || !s->connected() || !c.object) return;
    ++g_fired;
    int32_t count = 0;
    if (g_held || !H::ReadCount(c.object, count)) return;
    Send(*s, count, c.tag == kTagAdd, -1);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    const bool add = sg::WatchName(kRowAddPumpkin, kTagAdd, nullptr, &OnCountPost);
    const bool check = sg::WatchName(kRowCheck, kTagCheck, nullptr, &OnCountPost);
    if (!add || !check)
        UE_LOGE("halloween_sync: a watch on the pumpkins' count was refused (addPumpkin=%d check=%d)", add ? 1 : 0,
                check ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCuePumpkins) return false;
    if (!Running(N::Role::Client)) return true;
    const bool said = p.y == 1.f;
    if (!(said || p.y == 0.f) || !(p.x >= (said ? 1.f : 0.f) && p.x <= kCountMax) || p.x != std::floor(p.x)) {
        UE_LOGW("halloween_sync: a count the host's master cannot hold -- refused");
        return true;
    }
    const int32_t count = static_cast<int32_t>(p.x);
    void* const master = H::Master();
    if (!master) {
        if (!g_saidNoMaster) UE_LOGW("halloween_sync: CLIENT this world has no Halloween master -- no count is written");
        g_saidNoMaster = true;
        return true;
    }
    // Said: one less, then this machine's own addPumpkin, whose hint, laugh and thirteenth are the game's own.
    const bool ok = H::WriteCount(master, said ? count - 1 : count) && (!said || H::AddPumpkin(master));
    if (ok) ++(said ? g_counts.said : g_counts.quiet);
    UE_LOGI("halloween_sync: CLIENT the host's %d pumpkin(s), %s (ok=%d)", static_cast<int>(count),
            said ? "said" : "quiet", ok ? 1 : 0);
    return true;
}

void OnPeerWorldReady(int slot) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || slot <= 0 || g_held) return;
    void* const master = H::Master();
    int32_t count = 0;
    if (master && H::ReadCount(master, count)) Send(*s, count, false, slot);
}

void OnDisconnect() {
    g_counts = {};
    g_held = g_saidNoMaster = false;
}

void DevHold(bool held) { g_held = held; }

uint32_t DevFired() { return g_fired; }

Counts GetCounts() { return g_counts; }

}  // namespace coop::halloween_sync
