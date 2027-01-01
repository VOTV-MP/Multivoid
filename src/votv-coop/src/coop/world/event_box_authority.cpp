// coop/world/event_box_authority.cpp -- see coop/world/event_box_authority.h.

#include "coop/world/event_box_authority.h"

#include "coop/net/session.h"
#include "coop/world/event_cue_sync.h"   // RefusalsOff: the drill's red arm
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>

namespace coop::event_box_authority {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowOverlap, "event_box_authority", L"trigger_box_N_C",
           L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
UE_FACT_FN(kRowBeginDeferred, "event_box_authority", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
constexpr int kTag = 0x45564258;   // 'EVBX'

// The boxes whose walk-in makes props every peer shares, by the name the level gives each.
constexpr const wchar_t* kShared[] = {
    L"TB_event_arirToe",   // the dropped Ariral gun (toeStab, day 24)
};

// The spawners the replayed scares of a box run (mann, crys, fakeGrays), by the name's beginning. The rest of the scare, its dark, its
// noise and its steps, stays each player's own; what these set down is the host's, whose box runs for a client's puppet too.
constexpr const wchar_t* kSpawnTrigger = L"trigger_spawnProp_C";
constexpr const wchar_t* kScareSpawners[] = {
    L"trigger_mann_2", L"trigger_spawnProp2", L"prop193", L"prop194", L"prop195", L"prop196", L"prop197", L"prop198",
    L"trigger_spawnProp_crys", L"trigger_spawnProp4_2", L"trigger_spawnProp5",
};

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_spawnHookTried = false;
uint32_t g_scareRefusals = 0;

sg::Verdict OnOverlapPre(const sg::Call& call) {
    if (call.tag != kTag || !call.object || !coop::spawn_authority::IsActiveClientSession() || coop::event_cue_sync::RefusalsOff())
        return sg::Verdict::Run;
    for (const wchar_t* name : kShared) {
        if (!R::NameStartsWith(R::NameOf(call.object), name)) continue;
        static bool s_said = false;
        if (!s_said) {
            s_said = true;
            UE_LOGI("event_box: this client's %ls refused -- the host's box runs for this player's puppet", name);
        }
        return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

// CLIENT: the props of a replayed scare. The spawner's graph goes on past a null prop.
sg::Verdict OnBeginDeferredPre(void* /*context*/, void* source, const uint8_t* parms) {
    if (!source || !parms || !coop::spawn_authority::IsActiveClientSession() || coop::event_cue_sync::RefusalsOff() ||
        !R::NameEquals(R::NameOf(R::ClassOf(source)), kSpawnTrigger))
        return sg::Verdict::Run;
    for (const wchar_t* name : kScareSpawners) {
        if (!R::NameStartsWith(R::NameOf(source), name)) continue;
        if (g_scareRefusals++ == 0) UE_LOGI("event_box: this client's own prop of a scare refused (%ls) -- the host's comes", name);
        return sg::Verdict::Cancel;
    }
    return sg::Verdict::Run;
}

// One attempt once GameplayStatics is listed; Install is asked every tick until then.
void HookScareSpawns() {
    if (g_spawnHookTried) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeginDeferred);
    if (!fn) return;
    g_spawnHookTried = true;
    if (ue_wrap::ufunction_hook::InstallPreHook(fn, &OnBeginDeferredPre, /*armed=*/true))
        UE_LOGI("event_box: the replayed scares' spawners are watched");
    else
        UE_LOGE("event_box: the scares' spawners are not watched -- a client sets a second set of props down");
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    HookScareSpawns();
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowOverlap, kTag, &OnOverlapPre, nullptr))
        UE_LOGI("event_box: the watch on the event boxes' walk-in is registered");
    else
        UE_LOGE("event_box: the watch on the event boxes' walk-in was refused -- a client's puppet fires the host's box");
}

void OnDisconnect() { g_session.store(nullptr, std::memory_order_release); }

uint32_t DevScareRefusals() { return g_scareRefusals; }

}  // namespace coop::event_box_authority
