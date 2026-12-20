// coop/world/church_state_sync.cpp -- see coop/world/church_state_sync.h.

#include "coop/world/church_state_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // church_sync_off: the church drill's red
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/church.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>

namespace coop::church_state_sync {
namespace {

namespace N  = coop::net;
namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kRowUpdEyes, "church_state_sync", L"outsideChurch_C", L"updEyes", Declared);
constexpr int kTag = 0x43485331;      // 'CHS1'
constexpr int32_t kMaxHarvests = 1000;  // a harvest count past this is not the game's

std::atomic<N::Session*> g_session{nullptr};
bool g_tried = false;
int g_sentAngry = -1;
int32_t g_sentHarvests = 0;
uint32_t g_sent = 0, g_applied = 0;

N::Session* Running() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() ? s : nullptr;
}

bool Send(N::Session& s, bool angry, int32_t harvests, int toSlot) {
    N::EventCuePayload p{};
    p.cueId = kCueChurchState;
    p.x = angry ? 1.f : 0.f;
    p.y = static_cast<float>(harvests);
    const bool ok = toSlot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                               : s.SendReliableToSlot(toSlot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
    return ok;
}

void OnUpdEyesPost(const SG::Call& c) {
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Host) return;
    bool angry = false;
    int32_t harvests = 0;
    if (!ue_wrap::church::Read(c.object, angry, harvests)) return;
    if (g_sentAngry == (angry ? 1 : 0) && g_sentHarvests == harvests) return;
    g_sentAngry = angry ? 1 : 0;
    g_sentHarvests = harvests;
    if (!s->connected()) return;   // a joiner's world, the host's save, carries both
    Send(*s, angry, harvests, -1);
    UE_LOGI("church_state_sync: the host's church angry=%d harvests=%d -- sent to every client", angry ? 1 : 0,
            static_cast<int>(harvests));
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_tried) return;
    g_tried = true;
    // [dev] church_sync_off, the church drill's red: no watch, so a client's church keeps what it loaded.
    if (coop::config::ResolveFlag(coop::config_registry::rows::church_sync_off)) {
        UE_LOGI("church_state_sync: off (church_sync_off) -- a client's church keeps the state it loaded");
        return;
    }
    if (!SG::WatchName(kRowUpdEyes, kTag, nullptr, &OnUpdEyesPost))
        UE_LOGE("church_state_sync: the watch on outsideChurch_C::updEyes was refused -- a client's church keeps its own");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueChurchState) return false;
    N::Session* const s = Running();
    if (!s || s->role() != N::Role::Client) return true;
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || (p.x != 0.f && p.x != 1.f) || p.y < 0.f || p.y > kMaxHarvests ||
        p.y != std::floor(p.y))
        return true;   // not a state the host's church can hold
    void* const church = ue_wrap::church::Find();
    if (!church) return true;   // no church in this world: the next change, or the next join, carries it
    const bool angry = p.x == 1.f;
    const int32_t harvests = static_cast<int32_t>(p.y);
    const bool ok = ue_wrap::church::WriteAndShow(church, angry, harvests);
    if (ok) ++g_applied;
    UE_LOGI("church_state_sync: the host's church here, angry=%d harvests=%d (%s)", angry ? 1 : 0,
            static_cast<int>(harvests), ok ? "shown" : "NOT written");
    return true;
}

void OnDisconnect() {
    if (g_sent || g_applied) UE_LOGI("church_state_sync: session end -- states sent %u, shown here %u", g_sent, g_applied);
    g_sentAngry = -1;
    g_sentHarvests = 0;
    g_sent = g_applied = 0;
}

}  // namespace coop::church_state_sync
