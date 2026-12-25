// coop/items/inventory_pickup_sync.cpp -- see coop/items/inventory_pickup_sync.h.

#include "coop/items/inventory_pickup_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_sound.h"

#include "ue_wrap/engine/engine.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>

namespace coop::inventory_pickup_sync {
namespace {

namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
namespace sg = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowPlaySound2D, "inventory_pickup_sync", L"GameplayStatics", L"PlaySound2D", Declared);

std::atomic<coop::net::Session*> g_session{nullptr};

// Resolved once by Install on the game thread, before the hook goes in; read-only after.
ue_wrap::facts::Resolved g_playSound2DFn;
// The cue is judged by its name, which lives for the process, so no pointer to the asset is held.
R::FName g_cueName{};
int32_t g_offSound = -1;
int32_t g_offPitch = -1;
int32_t g_offWco   = -1;
bool    g_hooked  = false;
bool    g_refused = false;  // no retry mends what refused it
bool    g_armed   = false;  // the hook calls back only while a client session runs: every 2D sound passes this native

// Pre hook on UGameplayStatics::PlaySound2D: the collect's play comes from a Blueprint graph, a native call that
// ProcessEvent never carries. 2D sounds come at human-event rate game-wide (UI clicks, 2D cues); the body is three
// cached-offset reads and compares, leaving on the first mismatch, and every call runs. The predicate:
//   Sound is inventory_Cue    its name against the resolved one, two integer compares
//   1.05 < pitch < 1.2        the collect plays 1.1; the same cue on a climb plays 0.9
//   WorldContext == LOCAL     the collector. A puppet has no input stack and can never dispatch
//                             this; and the gamemode's own collect helper plays the same cue at
//                             the same pitch with ITSELF as the context, so this test is what
//                             makes the cue-and-pitch pair unambiguous.
// putObjectInventory2 plays the cue once, on its single success path, so one call that passes all three tests is one
// collect.
void SendIfCollect(const uint8_t* parms) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;

    void* const sound = UH::ReadParam<void*>(parms, g_offSound, nullptr);
    if (!sound) return;
    const R::FName& soundName = R::NameOf(sound);
    if (soundName.ComparisonIndex != g_cueName.ComparisonIndex || soundName.Number != g_cueName.Number) return;
    const float pitch = UH::ReadParam<float>(parms, g_offPitch, 0.f);
    if (pitch <= 1.05f || pitch >= 1.2f) return;  // rejects the climb play at 0.9
    void* const wco = UH::ReadParam<void*>(parms, g_offWco, nullptr);
    void* local = coop::players::Registry::Get().Local();
    if (!local || wco != local) return;

    ue_wrap::FVector loc{};
    if (!ue_wrap::engine::TryGetActorLocation(local, loc)) return;   // no blip without a position
    if (!std::isfinite(loc.X) || !std::isfinite(loc.Y) || !std::isfinite(loc.Z)) return;
    coop::net::InventoryPickupPayload payload{loc.X, loc.Y, loc.Z};
    s->SendReliable(coop::net::ReliableKind::InventoryPickup, &payload, sizeof(payload));
    UE_LOGI("inventory_pickup: broadcast collect blip at (%.0f, %.0f, %.0f)",
            loc.X, loc.Y, loc.Z);
}

sg::Verdict OnPlaySound2D(void* /*context*/, void* /*source*/, const uint8_t* parms) {
    SendIfCollect(parms);
    return sg::Verdict::Run;
}

void Hook() {
    if (!g_playSound2DFn) {
        // A native class, in the index from boot; a missing function would be an engine change.
        void* cls = ue_wrap::object_index::ClassByName(L"GameplayStatics");
        if (!cls) return;
        g_playSound2DFn = ue_wrap::facts::ResolveOn(kRowPlaySound2D, cls);
        if (!g_playSound2DFn) {
            UE_LOGE("inventory_pickup: GameplayStatics has no PlaySound2D -- blip sync disabled");
            g_refused = true;
            return;
        }
        g_offSound = R::FindParamOffset(g_playSound2DFn.Fn(), L"Sound");
        g_offPitch = R::FindParamOffset(g_playSound2DFn.Fn(), L"PitchMultiplier");
        g_offWco   = R::FindParamOffset(g_playSound2DFn.Fn(), L"WorldContextObject");
        if (g_offSound < 0 || g_offPitch < 0 || g_offWco < 0) {
            // Permanently DISABLED (no retry): a recook changed the signature, and re-walking it would miss again.
            UE_LOGW("inventory_pickup: PlaySound2D param offsets unresolved "
                    "(Sound=%d Pitch=%d WCO=%d) -- blip sync disabled",
                    g_offSound, g_offPitch, g_offWco);
            g_refused = true;
            return;
        }
    }
    // Neither failure below clears by retrying, so each disables the lane with one line, as the
    // offsets' does above.
    g_cueName = ue_wrap::fname_utils::StringToFName(L"inventory_Cue");
    if (g_cueName.ComparisonIndex == 0) {
        UE_LOGE("inventory_pickup: the cue's name did not convert -- blip sync disabled");
        g_refused = true;
        return;
    }
    if (!UH::InstallPreHook(g_playSound2DFn, &OnPlaySound2D, /*armed=*/false)) {
        UE_LOGE("inventory_pickup: no pre hook on PlaySound2D -- blip sync disabled");
        g_refused = true;
        return;
    }
    g_hooked = true;
    UE_LOGI("inventory_pickup: the PlaySound2D pre hook is installed "
            "(offs Sound=%d Pitch=%d WCO=%d, cue name index=%d)",
            g_offSound, g_offPitch, g_offWco, g_cueName.ComparisonIndex);
}

void Arm(bool want) {
    if (g_hooked && want != g_armed && UH::SetArmed(g_playSound2DFn.Fn(), &OnPlaySound2D, want)) g_armed = want;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_hooked && !g_refused) Hook();
    Arm(session && session->connected());
}

void OnReliable(const coop::net::InventoryPickupPayload& payload) {
    if (!GT::IsGameThread()) { UE_LOGW("inventory_pickup: OnReliable off-game-thread -- dropping"); return; }
    if (!std::isfinite(payload.x) || !std::isfinite(payload.y) || !std::isfinite(payload.z)) return;
    void* worldCtx = coop::players::Registry::Get().Local();
    if (!worldCtx) return;  // no local pawn yet -> no world to play in
    coop::prop_sound::PlayInventoryBlipAt(worldCtx, ue_wrap::FVector{payload.x, payload.y, payload.z});
    // The first sixty of the process: a peer's game sets how often this comes.
    static uint32_t s_said = 0;
    if (++s_said <= 60)
        UE_LOGI("inventory_pickup: played a peer's collect at (%.0f, %.0f, %.0f)", payload.x, payload.y, payload.z);
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    Arm(false);
}

}  // namespace coop::inventory_pickup_sync
