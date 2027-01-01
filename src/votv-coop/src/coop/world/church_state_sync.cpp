// coop/world/church_state_sync.cpp -- see coop/world/church_state_sync.h.

#include "coop/world/church_state_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/actors/church.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>

namespace coop::church_state_sync {
namespace {

namespace N  = coop::net;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowHarvested, "church_state_sync", L"outsideChurch_C", L"harvestedHerb", Declared);
UE_FACT_FN(kRowCheckQuartz, "church_state_sync", L"outsideChurch_C", L"checkQuartz", Declared);
constexpr int kTagHarvest = 0x43485301;  // 'CHS', then the call
constexpr int kTagQuartz = 0x43485302;
constexpr int32_t kScreamHarvests = 8;   // a harvest that leaves this many screams
constexpr int32_t kMaxHarvests = 1000;   // a harvest count past this is not the game's

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_held = false;  // [dev] a drill's hold on the send
Counts g_counts;

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// The host's church as it stands, to every client, or to the one `slot`.
void Send(N::Session& s, void* church, bool scream, int slot) {
    bool angry = false;
    int32_t harvests = 0;
    if (!ue_wrap::church::Read(church, angry, harvests)) return;
    N::EventCuePayload p{};
    p.cueId = kCueChurchState;
    p.x = angry ? 1.f : 0.f;
    p.y = static_cast<float>(harvests);
    p.z = scream ? 1.f : 0.f;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("church_state_sync: HOST the church angry=%d harvests=%d scream=%d, slot %d, sent=%d", angry ? 1 : 0,
            static_cast<int>(harvests), scream ? 1 : 0, slot, ok ? 1 : 0);
}

void OnChurchPost(const sg::Call& c) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || !s->connected() || g_held) return;
    bool angry = false;
    int32_t harvests = 0;
    const bool scream = c.tag == kTagHarvest && ue_wrap::church::Read(c.object, angry, harvests) &&
                        harvests >= kScreamHarvests;
    Send(*s, c.object, scream, -1);
}

bool Flag(float v) { return v == 0.f || v == 1.f; }

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    const bool harvest = sg::WatchName(kRowHarvested, kTagHarvest, nullptr, &OnChurchPost);
    const bool quartz = sg::WatchName(kRowCheckQuartz, kTagQuartz, nullptr, &OnChurchPost);
    if (!harvest || !quartz)
        UE_LOGE("church_state_sync: a watch on the church was refused (harvest=%d quartz=%d)", harvest ? 1 : 0,
                quartz ? 1 : 0);
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueChurchState) return false;
    if (!Running(N::Role::Client)) return true;
    if (!Flag(p.x) || !Flag(p.z) || !std::isfinite(p.y) || p.y < 0.f || p.y > kMaxHarvests || p.y != std::floor(p.y)) {
        UE_LOGW("church_state_sync: a state the host's church cannot hold -- refused");
        return true;
    }
    void* const church = ue_wrap::church::Find();
    const bool angry = p.x == 1.f;
    const int32_t harvests = static_cast<int32_t>(p.y);
    if (!church || !ue_wrap::church::Write(church, angry, harvests)) {
        UE_LOGW("church_state_sync: CLIENT no church to write angry=%d harvests=%d to", angry ? 1 : 0,
                static_cast<int>(harvests));
        return true;
    }
    ++g_counts.applied;
    // A church that calmed to nothing returns before it shows its eyes, so the host's stay as they were.
    if (angry || harvests > 0) ue_wrap::church::ShowEyes(church);
    const bool screamed = p.z == 1.f && ue_wrap::church::PlayScream(coop::players::Registry::Get().Local());
    if (screamed) ++g_counts.screams;
    UE_LOGI("church_state_sync: CLIENT the host's church angry=%d harvests=%d scream=%d", angry ? 1 : 0,
            static_cast<int>(harvests), screamed ? 1 : 0);
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running(N::Role::Host);
    if (!s || slot <= 0 || g_held) return;
    if (void* const church = ue_wrap::church::Find()) Send(*s, church, false, slot);
}

void OnDisconnect() {
    g_counts = {};
    g_held = false;
}

void DevHold(bool held) { g_held = held; }

Counts GetCounts() { return g_counts; }

}  // namespace coop::church_state_sync
