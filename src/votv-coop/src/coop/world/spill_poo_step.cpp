// coop/world/spill_poo_step.cpp -- see coop/world/spill_poo_step.h.

#include "coop/world/spill_poo_step.h"

#include "coop/world/spill_dev_flags.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace coop::spill_sync {
namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// prop_poo_C: its physicsImpact hit over 25 and its steppedOn (the stepping player slips) each leave a grime_poo_C.
UE_FACT_FN(kRowPooStep, "spill_sync", L"prop_poo_C", L"steppedOn", Declared);
constexpr int kTagPooStep = 0x53504C31;   // 'SPL1'

std::atomic<bool> g_host{false};
bool g_pooWatched = false, g_pooSettled = false, g_noBitSaid = false, g_refusedSaid = false;
ue_wrap::CachedObjRef g_pooStepFn;   // prop_poo_C.steppedOn's UFunction, as its pre last saw it
uintptr_t g_ownStepBit = 0;          // the scope bit the pre puts on a step this client's own player makes (ScopeBitFor)

// PRE of prop_poo_C.steppedOn. CLIENT: a step this client's own player makes is marked on the body's scope, which the
// gate unwinds on every path out of the body (a cancel, a fault the firewall absorbs), so the mark cannot outlive the
// step; a poo another player's body steps on is that player's to tell.
sg::Verdict OnPooStepPre(const sg::Call& c) {
    if (c.tag != kTagPooStep) return sg::Verdict::Run;
    if (!g_pooStepFn.Is(c.function)) g_pooStepFn.Set(c.function);
    static R::ParamOffset sPlayer(L"player");
    const int32_t off = c.function ? sPlayer.Of(c.function) : -1;
    void* stepper = nullptr;
    if (off >= 0 && c.locals) std::memcpy(&stepper, c.locals + off, sizeof(stepper));
    if (g_ownStepBit && !g_host.load(std::memory_order_relaxed) && stepper &&
        stepper == coop::players::Registry::Get().Local())
        sg::MarkScope(c, g_ownStepBit);
    return sg::Verdict::Run;
}

}  // namespace

bool InOwnPooStep() {
    void* const fn = g_pooStepFn.Get();
    return fn && g_ownStepBit && (sg::ScopeBits(fn) & g_ownStepBit) != 0;
}

void TickPooStepWatch(bool host) {
    g_host.store(host, std::memory_order_relaxed);
    // Registered once it is accepted: a refused watch is asked for again at the next tick, as the blood watch is.
    if (!g_pooWatched && !PooStepWatchOff()) {
        g_ownStepBit = sg::ScopeBitFor(&g_ownStepBit);
        if (!g_ownStepBit && !g_noBitSaid) {
            g_noBitSaid = true;
            UE_LOGE("spill: no scope bit for a poo's step -- a client's step on a poo leaves its splat there alone");
        }
        if (sg::WatchName(kRowPooStep, kTagPooStep, &OnPooStepPre, nullptr)) g_pooWatched = true;
        else if (!g_refusedSaid) {
            g_refusedSaid = true;
            UE_LOGE("spill: the watch on prop_poo_C.steppedOn was refused -- asked for again at each tick");
        }
    }
    if (g_pooWatched && !g_pooSettled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowPooStep, kTagPooStep)) {
            g_pooSettled = true;
            if (!sg::NameWatchLive(kRowPooStep, kTagPooStep))
                UE_LOGE("spill: the watch on prop_poo_C.steppedOn is not live -- a client's step on a poo leaves its splat there alone");
        }
    }
}

}  // namespace coop::spill_sync
