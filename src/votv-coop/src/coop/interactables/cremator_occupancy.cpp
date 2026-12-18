// coop/interactables/cremator_occupancy.cpp -- see coop/interactables/cremator_occupancy.h.

#include "coop/interactables/cremator_occupancy.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/cremator.h"
#include "ue_wrap/facts/function_row.h"

#include <vector>
#include <cstdint>
#include <cstring>

namespace coop::cremator_occupancy {
namespace {

namespace C  = ue_wrap::cremator;
namespace sg = ue_wrap::script_gate;

// The cremator's own begin-overlap of its `burning` component: the event that collects the sitter.
UE_FACT_FN(kRowBurningOverlap, "cremator_occupancy", L"cremator_C",
           L"BndEvt__cremator_burning_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
constexpr int kTagOverlap = 0x43444F43;  // 'CDOC'

// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<OverlapFn> g_listeners;

// Post, on the game thread: the body has run, so the cremator's own begin-overlap handling is done.
void OnOverlapPost(const sg::Call& c) {
    if (g_listeners.empty() || !c.object || !c.function || !c.locals) return;
    static void*   sFn = nullptr;
    static int32_t sOtherOff = -1;
    if (c.function != sFn) {
        sFn = c.function;
        sOtherOff = ue_wrap::reflection::FindParamOffset(c.function, L"OtherActor");
    }
    if (sOtherOff < 0) return;
    void* other = nullptr;
    std::memcpy(&other, c.locals + sOtherOff, sizeof(other));
    for (size_t i = 0; i < g_listeners.size(); ++i) g_listeners[i](c.object, other);
}

}  // namespace

bool AddListener(OverlapFn fn) {
    if (!fn) return false;
    bool known = false;
    for (OverlapFn f : g_listeners) known = known || f == fn;
    if (!known) g_listeners.push_back(fn);
    static bool sTried = false;
    if (!sTried) {
        sTried = true;
        // A refusal is final for this game build: one attempt, the outcome said once.
        if (!sg::WatchName(kRowBurningOverlap, kTagOverlap, nullptr, &OnOverlapPost))
            UE_LOGE("cremator_occupancy: the watch on the burning overlap was refused -- no cremator occupancy is heard");
    }
    return sg::NameWatchLive(kRowBurningOverlap, kTagOverlap);
}

bool WatchLive() { return sg::NameWatchLive(kRowBurningOverlap, kTagOverlap); }

bool IsOverlapping(void* cremator, void* actor) {
    return C::OverlapsBurnVolume(cremator, actor);
}

}  // namespace coop::cremator_occupancy
