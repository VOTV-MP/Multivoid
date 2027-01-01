// coop/props/gclock_join.cpp -- see coop/props/gclock_join.h.

#include "coop/props/gclock_join.h"

#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld: false until this client's world is ready

#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/daynightcycle.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

namespace coop::gclock_join {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowTick, "gclock_join", L"prop_gclock_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowGraph, "gclock_join", L"prop_gclock_C", L"ExecuteUbergraph_prop_gclock", Declared);
constexpr int kTag = 0x47434C4B;          // 'GCLK'
constexpr int32_t kBells = 70;            // the graph's entry a strike's delay ends at: its chime is over, its bells begin
constexpr uint64_t kSettleMs = 10000;     // the host's props and its clock reach a joined world within this
constexpr uint64_t kToBellsMs = 15000;    // a strike's bells come 15.5 s after its chime

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_asked = false;
uint64_t g_settledAt = 0;   // 0: this client's world is not announced yet

std::vector<void*> g_hushed;   // compared only: the clocks of the joined world whose chime was ended

// The save's clocks tick before the watches stand, so their strike of the join has begun: its chime is ended here, its bells below.
void Hush(void* clock) {
    if (std::find(g_hushed.begin(), g_hushed.end(), clock) != g_hushed.end()) return;
    g_hushed.push_back(clock);
    static R::InstanceOffset s_chime(L"audio_chime");
    const int32_t off = s_chime.Of(clock);
    void* const chime = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(clock) + off) : nullptr;
    if (chime && R::IsLive(chime)) ue_wrap::component_calls::CallParamlessNamed(chime, L"Stop");
}

sg::Verdict OnTickPre(const sg::Call& c) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Client || !c.object) return sg::Verdict::Run;
    if (g_settledAt && coop::net::NowMs() >= g_settledAt) return sg::Verdict::Run;
    Hush(c.object);
    int32_t hour = 0, minute = 0, day = 0;
    if (ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day)) ue_wrap::field_io::WriteIntProperty(c.object, L"hourChange", hour);
    return sg::Verdict::Run;
}

// The bells of a strike begun before this client's world settled.
sg::Verdict OnGraphPre(const sg::Call& c) {
    static R::ParamOffset s_entry(L"EntryPoint");
    const int32_t off = s_entry.Of(c.function);
    if (off < 0 || !c.locals || *reinterpret_cast<const int32_t*>(c.locals + off) != kBells) return sg::Verdict::Run;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Client) return sg::Verdict::Run;
    if (g_settledAt && coop::net::NowMs() >= g_settledAt + kToBellsMs) return sg::Verdict::Run;
    UE_LOGI("gclock_join: a clock's bells of the join are not rung");
    return sg::Verdict::Cancel;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!coop::net_pump::IsInAnnouncedWorld(coop::players::Registry::Get().Local())) g_settledAt = 0;
    else if (!g_settledAt) {
        g_settledAt = coop::net::NowMs() + kSettleMs;
        g_hushed.clear();
    }
    if (g_asked) return;
    g_asked = true;
    if (!sg::WatchName(kRowTick, kTag, &OnTickPre, nullptr) || !sg::WatchName(kRowGraph, kTag, &OnGraphPre, nullptr))
        UE_LOGW("gclock_join: the watches on the grandfather clock did not register -- a joiner's clocks strike at its join");
}

}  // namespace coop::gclock_join
