// coop/interactables/world_repair.cpp -- see coop/interactables/world_repair.h.

#include "coop/interactables/world_repair.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/server_upgrade_sync.h"  // MarkDue: a remade box's levels
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"

#include "ue_wrap/core/game_thread.h"  // FrameSerial
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include "l10n/l10n.h"

#include <atomic>

namespace coop::world_repair {
namespace {

namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;

std::atomic<coop::net::Session*> g_session{nullptr};
Counts g_counts;
unsigned long long g_lineFrame = ~0ull;  // the frame whose refusals have been told

UE_FACT_FN(kRowDeleteErrors, "world_repair", L"ui_settings_C", L"deleteErrors", Declared);
UE_FACT_FN(kRowDeleteWalls, "world_repair", L"ui_settings_C", L"deleteWalls", Declared);
UE_FACT_FN(kRowRespawnServer, "world_repair", L"dish_C", L"respawnServer", Declared);
constexpr int kTagDeleteErrors = 0x57524531;   // 'WRE1'
constexpr int kTagDeleteWalls = 0x57525732;    // 'WRW2'
constexpr int kTagRespawnServer = 0x57525333;  // 'WRS3'

bool ClientSession() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == coop::net::Role::Client;
}

// [dev] gate_red=1: a client's call runs as the game has it.
bool GateRed() {
    static const bool on = [] {
        const bool red = coop::config::ResolveFlag(coop::config_registry::rows::gate_red);
        if (red) UE_LOGW("world_repair: [dev] gate_red=1 -- a client's repair of the world runs");
        return red;
    }();
    return on;
}

// CLIENT: the repair is the host's.
sg::Verdict OnRepairPre(const sg::Call& call) {
    if (!ClientSession() || GateRed()) return sg::Verdict::Run;
    const Verb verb = call.tag == kTagDeleteErrors ? Verb::DeleteErrors
                      : call.tag == kTagDeleteWalls ? Verb::DeleteWalls
                                                    : Verb::RespawnServer;
    ++g_counts.refused[static_cast<int>(verb)];
    const unsigned long long frame = GT::FrameSerial();
    if (frame != g_lineFrame) {  // the server button calls every dish in one frame
        g_lineFrame = frame;
        ++g_counts.lines[static_cast<int>(verb)];
        coop::hint_feed::Say(l10n::T("Only the host can use this button."), coop::hint_feed::Kind::Refusal);
        UE_LOGI("world_repair: this client's repair of the world refused -- it is the host's");
    }
    return sg::Verdict::Cancel;
}

// HOST: the upgrade levels are the one part of a remade box that no lane polls.
void OnRespawnPost(const sg::Call&) {
    coop::server_upgrade_sync::MarkDue();
}

struct Watch {
    const ue_wrap::facts::Function* row;
    int        tag;
    sg::PostFn post;
};
const Watch kWatches[] = {
    {&kRowDeleteErrors, kTagDeleteErrors, nullptr},
    {&kRowDeleteWalls, kTagDeleteWalls, nullptr},
    {&kRowRespawnServer, kTagRespawnServer, &OnRespawnPost},
};
bool g_watchesTaken = false;

void RegisterWatches() {
    if (g_watchesTaken) return;
    g_watchesTaken = true;
    for (const Watch& w : kWatches) {
        if (!sg::WatchName(*w.row, w.tag, &OnRepairPre, w.post)) {
            UE_LOGE("world_repair: the gate took no watch on %ls::%ls -- a client runs that repair on its own world",
                    w.row->Class(), w.row->Name());
            continue;
        }
        if (sg::NameWatchLive(*w.row, w.tag))
            UE_LOGI("world_repair: the watch on %ls::%ls is registered", w.row->Class(), w.row->Name());
        else
            UE_LOGE("world_repair: the watch on %ls::%ls is dead -- a client runs that repair on its own world",
                    w.row->Class(), w.row->Name());
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    RegisterWatches();
}

void OnDisconnect() {
    uint64_t refused = 0;
    for (const uint64_t n : g_counts.refused) refused += n;
    if (refused)
        UE_LOGI("world_repair: session end -- %llu call(s) refused", static_cast<unsigned long long>(refused));
    g_counts = Counts{};
    g_lineFrame = ~0ull;
    g_session.store(nullptr, std::memory_order_release);
}

Counts LaneCounts() { return g_counts; }

}  // namespace coop::world_repair
