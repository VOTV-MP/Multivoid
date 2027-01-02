// coop/world/event_box_authority.cpp -- see coop/world/event_box_authority.h.

#include "coop/world/event_box_authority.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/world/event_cue_sync.h"   // RefusalsOff: the drill's red arm
#include "coop/world/spawn_authority.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstring>

namespace coop::event_box_authority {
namespace {

namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowOverlap, "event_box_authority", L"trigger_box_N_C",
           L"BndEvt__Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
constexpr int kTag = 0x45564258;   // 'EVBX'
UE_FACT_FN(kRowBeginDeferred, "event_box_authority", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
constexpr const wchar_t* kChamberTrigger = L"trigger_tpChamberSpawn_C";
constexpr const wchar_t* kChamber = L"prop_teleportChamber_C";

// The boxes whose walk-in makes what every peer shares, by the name the level gives each.
constexpr const wchar_t* kShared[] = {
    L"TB_event_arirToe",     // the dropped Ariral gun (toeStab, day 24)
    L"TB_event_arirAppear",  // the Ariral ship outside the signal lab (coop/world/event_show_sync)
    L"TB_event_obelisk",     // the falling obelisk, at the signal lab's windows (coop/world/obelisk_sync)
};

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_spawnHookTried = false;
int32_t g_offClass = -1;          // the spawn's ActorClass parameter
uint32_t g_chamberRefusals = 0;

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

// [dev] chamber_refuse_off, the chamber drill's red: a client's trigger makes its own chamber, as before.
bool ChamberRed() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::chamber_refuse_off);
    return s;
}

// CLIENT: the chamber its own trigger spawns. The trigger's graph goes on past a null chamber to its show; a mirror of the
// host's chamber is spawned by us, with no trigger as its source.
sg::Verdict OnBeginDeferredPre(void* /*context*/, void* source, const uint8_t* parms) {
    if (!source || !parms || !coop::spawn_authority::IsActiveClientSession() ||
        !R::NameEquals(R::NameOf(R::ClassOf(source)), kChamberTrigger) || ChamberRed())
        return sg::Verdict::Run;
    void* cls = nullptr;
    std::memcpy(&cls, parms + g_offClass, sizeof(cls));
    if (!cls || !R::NameEquals(R::NameOf(cls), kChamber)) return sg::Verdict::Run;
    if (g_chamberRefusals++ == 0) UE_LOGI("event_box: this client's own teleport chamber refused -- the host's stands");
    return sg::Verdict::Cancel;
}

// One attempt once GameplayStatics is listed; Install is asked every tick until then.
void HookChamberSpawn() {
    if (g_spawnHookTried) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeginDeferred);
    if (!fn) return;
    g_spawnHookTried = true;
    g_offClass = R::FindParamOffset(fn.Fn(), L"ActorClass");
    if (g_offClass >= 0 && ue_wrap::ufunction_hook::InstallPreHook(fn, &OnBeginDeferredPre, /*armed=*/true))
        UE_LOGI("event_box: the teleport chamber trigger's spawn is watched");
    else
        UE_LOGE("event_box: the chamber trigger's spawn is not hooked (class offset %d) -- a client makes a second chamber",
                g_offClass);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    HookChamberSpawn();
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (sg::WatchName(kRowOverlap, kTag, &OnOverlapPre, nullptr))
        UE_LOGI("event_box: the watch on the event boxes' walk-in is registered");
    else
        UE_LOGE("event_box: the watch on the event boxes' walk-in was refused -- a client's puppet fires the host's box");
}

void OnDisconnect() { g_session.store(nullptr, std::memory_order_release); }

uint32_t DevChamberRefusals() { return g_chamberRefusals; }

}  // namespace coop::event_box_authority
