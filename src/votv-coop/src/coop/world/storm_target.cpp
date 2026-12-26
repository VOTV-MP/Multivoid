// coop/world/storm_target.cpp -- see coop/world/storm_target.h.

#include "coop/world/storm_target.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the strike drill's red arm of the roll
#include "coop/creatures/served_player.h"
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <optional>
#include <random>

namespace coop::storm_target {
namespace {

namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowRoll, "storm_target", L"outsideChurch_C", L"fireLightningAtPlayer", Declared);
UE_FACT_FN(kRowAnalyzerBeginPlay, "storm_target", L"lightningHeightAnalyzer_C", L"ReceiveBeginPlay", Declared);
constexpr int kRollTag = 0x53544d52;      // 'STMR'
constexpr int kAnalyzerTag = 0x53544d41;  // 'STMA'

std::atomic<coop::net::Session*> g_session{nullptr};

// Game thread, but for the session pointer.
bool    g_gateAsked = false;
void*   g_served = nullptr;  // the church recorded for the running roll
void*   g_rollFn = nullptr;  // the roll's function, as its PRE last saw it
uint8_t g_rolledFor = coop::players::kPeerIdHost;
int     g_forced = -1;  // a drill's slot for the next roll
uint32_t g_cancelled = 0;  // rolls with nobody in the world

// The strike drill's red arm: the roll is picked but no guest is served.
bool RollHostOnly() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::strike_red) == "host_only";
    return on;
}

// The level-visit drill's red arm: a player in a visited map is picked too.
bool PickVisitors() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::strike_red) == "visited";
    return on;
}

// Whether the host's player stands in the world, and not in a visited map.
bool HostInWorld() { return PickVisitors() || !coop::level_visit::CurrentLevel(); }

void EndServe() {
    if (!g_served) return;
    coop::served_player::Unserve(g_served);
    g_served = nullptr;
}

sg::Verdict OnRollPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return sg::Verdict::Run;
    EndServe();  // a roll whose POST was skipped
    g_rollFn = call.function;
    const std::optional<uint8_t> picked = g_forced >= 0 ? static_cast<uint8_t>(g_forced) : PickSlot(*s);
    g_forced = -1;
    if (!picked) {  // no player is in the world
        ++g_cancelled;
        return sg::Verdict::Cancel;
    }
    g_rolledFor = *picked;
    if (g_rolledFor != coop::players::kPeerIdHost && !RollHostOnly()) {
        if (coop::served_player::Serve(call.object, g_rolledFor, coop::served_player::kPlayerPawn))
            g_served = call.object;
        else if (HostInWorld())
            g_rolledFor = coop::players::kPeerIdHost;  // the seam is not ready: the roll reads the host's player
        else
            return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

void OnRollPost(const sg::Call& /*call*/) { EndServe(); }

// A roll that passes its chance bears the analyzer inside its own body; one born elsewhere is no roll's.
sg::Verdict OnAnalyzerPre(const sg::Call& /*call*/) {
    if (g_rollFn && sg::IsBodyActive(g_rollFn))
        UE_LOGI("storm_target: a lightning roll put its analyzer around slot %u's player",
                static_cast<unsigned>(g_rolledFor));
    return sg::Verdict::Run;
}

}  // namespace

// One at random among the host's player and every guest whose world is ready and whose puppet has a pose, without those in
// a visited map.
std::optional<uint8_t> PickSlot(const coop::net::Session& s) {
    static std::mt19937 rng{std::random_device{}()};
    uint8_t slots[coop::players::kMaxPeers] = {};
    int count = 0;
    if (HostInWorld()) slots[count++] = coop::players::kPeerIdHost;
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        if (!s.IsSlotWorldReady(slot) || (coop::level_visit::SlotBelow(slot) && !PickVisitors())) continue;
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
        if (rp && rp->valid() && rp->HasPose()) slots[count++] = static_cast<uint8_t>(slot);
    }
    if (count == 0) return std::nullopt;
    return slots[std::uniform_int_distribution<int>(0, count - 1)(rng)];
}

void DevForceNextPick(uint8_t slot) { g_forced = slot; }
uint32_t DevRollsCancelled() { return g_cancelled; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_gateAsked) return;
    g_gateAsked = true;
    if (!sg::WatchName(kRowRoll, kRollTag, &OnRollPre, &OnRollPost))
        UE_LOGE("storm_target: the script gate refused the watch on outsideChurch_C.fireLightningAtPlayer -- every "
                "lightning roll is around the host's player");
    if (!sg::WatchName(kRowAnalyzerBeginPlay, kAnalyzerTag, &OnAnalyzerPre, nullptr))
        UE_LOGW("storm_target: the script gate refused the watch on the analyzer's begin play -- the rolls are not "
                "logged");
}

void OnDisconnect() {
    g_served = nullptr;
    g_rollFn = nullptr;
    g_forced = -1;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::storm_target
