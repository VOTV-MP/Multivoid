// coop/props/prop_act_fire.cpp -- see coop/props/prop_act_fire.h: the watches that keep a peer's copy from running its own fire.

#include "coop/props/prop_act_fire.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::prop_act_fire {
namespace {

namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowTick, "prop_act_fire", L"comp_flammable_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSpread, "prop_act_fire", L"comp_flammable_C", L"spreadFire", Declared);
UE_FACT_FN(kRowIgniteS, "prop_act_fire", L"comp_flammable_C", L"ignite_s", Declared);
UE_FACT_FN(kRowExtinguish, "prop_act_fire", L"comp_flammable_C", L"extinguish", Declared);

constexpr int kTagTick = 0x50414601, kTagSpread = 0x50414602, kTagIgniteS = 0x50414603, kTagExtinguish = 0x50414604;   // "PAF" 1..4

Counts g_counts;
bool g_said[4] = {};
bool g_registered = false;
bool g_settled = false;
int  g_refused = 0;   // watches the gate refused at registration: they have no table entry to settle on

R::InstanceOffset s_owner(L"owner");

// The red of the fire drill (the CLIENT): never set. A peer's copy runs its own fire, so the drill must say FAIL at the first copy
// tick or spread that runs.
bool ClientRunsOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::fire_client_runs_on);
    return s;
}

// The element the component's owner carries, or none: one pointer read, then the registry's reverse.
bool OwnerCarriesElement(void* comp) {
    const int32_t off = comp ? s_owner.Of(comp) : -1;
    void* const owner = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(comp) + off) : nullptr;
    return owner && EL::Registry::Get().EidForActor(owner) != EL::kInvalidId;
}

// CLIENT: a copy of the host's element runs no fire of its own: the role is tested first, since the tick's PRE fires per burning
// component each interval. A component whose owner has no element (a toilet, a chip pile) is the game's own, a named gap.
sg::Verdict PrePeer(const sg::Call& c, unsigned& count, bool& said, const char* what) {
    if (!coop::spawn_authority::IsActiveClientSession() || ClientRunsOn() || !OwnerCarriesElement(c.object)) return sg::Verdict::Run;
    ++count;
    if (!said) {
        said = true;
        UE_LOGI("prop_act_fire: CLIENT a copy's own %s is cancelled (the host's fire is shown; said once)", what);
    }
    return sg::Verdict::Cancel;
}

sg::Verdict PreTick(const sg::Call& c) { return PrePeer(c, g_counts.tickCancelled, g_said[0], "fire tick"); }
sg::Verdict PreSpread(const sg::Call& c) { return PrePeer(c, g_counts.spreadCancelled, g_said[1], "spread"); }
sg::Verdict PreIgniteS(const sg::Call& c) { return PrePeer(c, g_counts.igniteCancelled, g_said[2], "ignite"); }
sg::Verdict PreExtinguish(const sg::Call& c) { return PrePeer(c, g_counts.extinguishCancelled, g_said[3], "extinguish"); }

struct WatchDef {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
};
constexpr WatchDef kWatches[] = {
    {&kRowTick, kTagTick, &PreTick},
    {&kRowSpread, kTagSpread, &PreSpread},
    {&kRowIgniteS, kTagIgniteS, &PreIgniteS},
    {&kRowExtinguish, kTagExtinguish, &PreExtinguish},
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

}  // namespace

Counts Read() { return g_counts; }

void Install() {
    if (g_registered) return;
    g_registered = true;
    for (const WatchDef& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, w.pre, nullptr)) {
            ++g_refused;
            UE_LOGE("prop_act_fire: the script-body gate refused the watch on %ls::%ls -- a peer's copy of that fire stays its own",
                    w.row->Class() ? w.row->Class() : L"*", w.row->Name());
        }
}

void Tick() {
    if (g_settled || !g_registered) return;
    sg::ResolvePendingNames();
    int live = 0, settled = 0;
    for (const WatchDef& w : kWatches) {
        if (sg::NameWatchLive(*w.row, w.tag)) ++live;
        if (sg::NameWatchSettled(*w.row, w.tag)) ++settled;
    }
    // A refused watch is settled dead: it has no table entry, so it is neither live nor settled there.
    if (live == kWatchCount) {
        g_settled = true;
        UE_LOGI("prop_act_fire: the fire watches are live (the flammable's tick, spread, ignite and extinguish)");
    } else if (settled + g_refused == kWatchCount) {
        g_settled = true;
        UE_LOGE("prop_act_fire: %d of %d fire watches are dead and %d were refused -- a peer's copy runs that part of its own fire",
                kWatchCount - live - g_refused, kWatchCount, g_refused);
    }
}

void OnDisconnect() {
    if (g_counts.tickCancelled || g_counts.spreadCancelled || g_counts.igniteCancelled || g_counts.extinguishCancelled)
        UE_LOGI("prop_act_fire: session end -- cancelled on a copy: tick %u, spread %u, ignite %u, extinguish %u", g_counts.tickCancelled,
                g_counts.spreadCancelled, g_counts.igniteCancelled, g_counts.extinguishCancelled);
    g_counts = Counts{};
    for (bool& said : g_said) said = false;
}

}  // namespace coop::prop_act_fire
