// coop/dev/flashlight_setup.cpp -- the dev flashlight setup: the autotests' helpers and the rig's light held on.
// See coop/dev/flashlight_setup.h.

#include "coop/dev/flashlight_setup.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/actors/begin_equipment.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::dev::flashlight_setup {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

// The game's own F press (its release) writes `flashlight` and calls `Flashlight Update`, which shows or hides the
// light, clicks and tells the delegate. `updateFlashlight` recomputes `hasFlashlight` from the worn equipment.
UE_FACT_FN(kRowFlashlightUpdate, "flashlight_setup", L"mainPlayer_C", L"Flashlight Update", Declared);
UE_FACT_FN(kRowUpdateFlashlight, "flashlight_setup", L"mainPlayer_C", L"updateFlashlight", Declared);

// Cached reflection state (resolved on first call, then constant).
struct Cache {
    ue_wrap::CachedObjRef mainGameInstance;  // UmainGameInstance_C*
    int32_t saveGameInstOff = -1;       // mainGameInstance_C::save_gameInst
    void* saveSlotClass = nullptr;
    int32_t batteryOff = -1;            // saveSlot.battery (float)
    int32_t flashlightBatteryOff = -1;  // saveSlot.flashlightBattery (TSubclassOf<Aprop_batts_C>)
    void* battsClass = nullptr;         // UClass* for prop_batts_C
};
Cache g_cache;

// The charge below which the rig's slow top-up refills; the scale is 0-100.
constexpr float kRefillBelow = 40.f;
// The top-up's cadence. The drain is 0.1 per second of light, so a check every 20 s never lets the charge reach empty.
constexpr uint64_t kTopUpEveryMs = 20000;

bool g_rigArmed = false;       // an apply reached a lit flashlight on this process: the top-up may read the charge
uint64_t g_nextTopUpMs = 0;

bool EnsureReflectionResolved(void* mainPlayer) {
    if (!mainPlayer) return false;

    if (g_cache.mainGameInstance.Raw() && !g_cache.mainGameInstance.Alive())
        g_cache.mainGameInstance.Reset();
    if (!g_cache.mainGameInstance.Raw()) {
        g_cache.mainGameInstance.Set(R::FindObjectByClass(P::name::GameInstanceClass));
        if (!g_cache.mainGameInstance.Raw()) {
            UE_LOGW("flashlight_setup: mainGameInstance_C not yet alive");
            return false;
        }
    }
    if (g_cache.saveGameInstOff < 0) {
        void* giClass = R::ClassOf(g_cache.mainGameInstance.Raw());
        if (giClass) g_cache.saveGameInstOff = R::FindPropertyOffset(giClass, L"save_gameInst");
        if (g_cache.saveGameInstOff < 0) {
            UE_LOGW("flashlight_setup: save_gameInst offset not found on mainGameInstance");
            return false;
        }
    }
    if (!g_cache.saveSlotClass) {
        g_cache.saveSlotClass = R::FindClass(P::name::SaveSlotClass);
        if (!g_cache.saveSlotClass) {
            UE_LOGW("flashlight_setup: saveSlot_C class not yet alive");
            return false;
        }
    }
    if (g_cache.batteryOff < 0)
        g_cache.batteryOff = R::FindPropertyOffset(g_cache.saveSlotClass, L"battery");
    if (g_cache.flashlightBatteryOff < 0)
        g_cache.flashlightBatteryOff =
            R::FindPropertyOffset(g_cache.saveSlotClass, L"flashlightBattery");
    if (g_cache.batteryOff < 0 || g_cache.flashlightBatteryOff < 0) {
        UE_LOGW("flashlight_setup: saveSlot offsets unresolved "
                "(battery=%d flashlightBattery=%d)",
                g_cache.batteryOff, g_cache.flashlightBatteryOff);
        return false;
    }
    if (!g_cache.battsClass) {
        g_cache.battsClass = R::FindClass(P::name::BattsClass);
        if (!g_cache.battsClass) {
            UE_LOGW("flashlight_setup: prop_batts_C class not yet alive");
            return false;
        }
    }
    return true;
}

void* GetLiveSaveSlot() {
    if (!g_cache.mainGameInstance.Raw() || g_cache.saveGameInstOff < 0) return nullptr;
    return *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(g_cache.mainGameInstance.Raw()) + g_cache.saveGameInstOff);
}

// The live charge, or -1 when the slot or the offsets are not there. Needs EnsureReflectionResolved to have run.
float ReadBattery() {
    void* slot = GetLiveSaveSlot();
    if (!slot || g_cache.batteryOff < 0) return -1.f;
    return *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(slot) + g_cache.batteryOff);
}

// A parameterless mainPlayer function by its row, through the engine's own dispatch (so the POST observers on it run:
// the wire sends the light's state). False when the row does not resolve or the call faulted.
bool CallPlayerFn(void* mainPlayer, const ue_wrap::facts::Function& row) {
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(row);
    if (!fn) {
        UE_LOGW("flashlight_setup: '%ls' not found on %ls", row.Name(), row.Class());
        return false;
    }
    const bool ok = R::CallFunction(mainPlayer, fn.Fn(), nullptr);
    if (!ok) UE_LOGW("flashlight_setup: '%ls' faulted", row.Name());
    return ok;
}

bool Enabled() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::rig_flashlight) == "on";
    return on;
}

// The local player holds a charged flashlight and its light is lit, the game's way: the equipment through the
// gamemode's AddEquipment, the charge in the live save slot, the light through `flashlight` and `Flashlight Update`.
// Idempotent: a lit flashlight is left as it is, so the milestones that repeat (a rejoin) never switch it off.
void ApplyLightOn(const char* why) {
    void* mp = coop::players::Registry::Get().Local();
    E::MainPlayerFlashlightState fl{};
    if (!mp || !E::ReadMainPlayerFlashlightState(mp, fl)) {
        UE_LOGW("flashlight_setup: rig light (%s): no local player yet", why);
        return;
    }
    if (!fl.hasFlashlight) {
        GiveFlashlight(mp);
        if (E::ReadMainPlayerFlashlightState(mp, fl) && !fl.hasFlashlight) {
            CallPlayerFn(mp, kRowUpdateFlashlight);
            E::ReadMainPlayerFlashlightState(mp, fl);
        }
        if (!fl.hasFlashlight) {
            UE_LOGW("flashlight_setup: rig light (%s): the player holds no flashlight after the equip", why);
            return;
        }
    }
    if (!SetBatteryFull(mp)) return;
    if (!fl.flashlight) {
        E::WriteMainPlayerFlashlight(mp, true);
        CallPlayerFn(mp, kRowFlashlightUpdate);
    }
    E::MainPlayerFlashlightState now{};
    E::FlashlightSnapshot snap{};
    void* light = E::GetMainPlayerLightR(mp);
    const bool read = E::ReadMainPlayerFlashlightState(mp, now) && light && E::ReadFlashlightSnapshot(light, snap);
    const bool lit = read && now.hasFlashlight && now.flashlight && snap.visible;
    UE_LOGI("flashlight_setup: rig light (%s): hasFlashlight=%d flashlight=%d lightVisible=%d intensity=%.2f "
            "battery=%.1f -> %s",
            why, read && now.hasFlashlight ? 1 : 0, read && now.flashlight ? 1 : 0, read && snap.visible ? 1 : 0,
            read ? snap.intensity : 0.f, ReadBattery(), lit ? "ON" : "NOT ON");
    g_rigArmed = lit;
}

}  // namespace

bool GiveFlashlight(void* /*mainPlayer*/) {
    const bool ok = ue_wrap::begin_equipment::GiveFromClass(P::name::FlashlightEquipmentClass);
    UE_LOGI("flashlight_setup: GiveFlashlight: begin_equipment(%ls) -> %d", P::name::FlashlightEquipmentClass,
            ok ? 1 : 0);
    return ok;
}

bool SetBatteryFull(void* mainPlayer) {
    if (!EnsureReflectionResolved(mainPlayer)) return false;
    void* slot = GetLiveSaveSlot();
    if (!slot) {
        UE_LOGW("flashlight_setup: SetBatteryFull: saveSlot null (save not loaded yet)");
        return false;
    }
    auto* slotBytes = reinterpret_cast<uint8_t*>(slot);
    const float prevBattery = *reinterpret_cast<float*>(slotBytes + g_cache.batteryOff);
    void* prevBatteryClass = *reinterpret_cast<void**>(
        slotBytes + g_cache.flashlightBatteryOff);

    // VOTV's battery scale is 0-100 (a percentage), NOT 0-1 -- a fresh save reads about 98.7. 100.0
    // is a full charge; a 1.0 default would set it to 1%.
    *reinterpret_cast<float*>(slotBytes + g_cache.batteryOff) = 100.f;
    *reinterpret_cast<void**>(slotBytes + g_cache.flashlightBatteryOff) = g_cache.battsClass;

    UE_LOGI("flashlight_setup: SetBatteryFull: saveSlot=%p battery %.2f->100.00 "
            "flashlightBattery %p->%p (prop_batts_C)",
            slot, prevBattery, prevBatteryClass, g_cache.battsClass);
    return true;
}

bool EnsureFlashlightReady(void* mainPlayer) {
    if (!EnsureReflectionResolved(mainPlayer)) return false;

    // Read current state: hasFlashlight + saveSlot.battery + flashlightBattery.
    const bool hadFlashlight = *reinterpret_cast<bool*>(
        reinterpret_cast<uint8_t*>(mainPlayer) + P::off::AmainPlayer_hasFlashlight);
    const bool crankFlashlight = *reinterpret_cast<bool*>(
        reinterpret_cast<uint8_t*>(mainPlayer) + P::off::AmainPlayer_crankFlashlight);

    void* slot = GetLiveSaveSlot();
    float battery = -1.f;
    void* batteryClass = nullptr;
    if (slot) {
        battery = *reinterpret_cast<float*>(
            reinterpret_cast<uint8_t*>(slot) + g_cache.batteryOff);
        batteryClass = *reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(slot) + g_cache.flashlightBatteryOff);
    }
    UE_LOGI("flashlight_setup: pre-state: hasFlashlight=%d crank=%d battery=%.2f "
            "batteryClass=%p saveSlot=%p",
            hadFlashlight ? 1 : 0, crankFlashlight ? 1 : 0, battery, batteryClass, slot);

    // Give the flashlight if missing: a second one is refused by the game ("This type is already equipped"), but
    // the call is skipped when hasFlashlight is already true.
    if (!hadFlashlight) {
        GiveFlashlight(mainPlayer);
    } else {
        UE_LOGI("flashlight_setup: hasFlashlight already true -- skipping GiveFlashlight");
    }

    // Always top off the battery -- save may have a discharged one.
    SetBatteryFull(mainPlayer);

    // Re-read for post-state log.
    const bool nowHasFlashlight = *reinterpret_cast<bool*>(
        reinterpret_cast<uint8_t*>(mainPlayer) + P::off::AmainPlayer_hasFlashlight);
    float nowBattery = -1.f;
    if (slot) {
        nowBattery = *reinterpret_cast<float*>(
            reinterpret_cast<uint8_t*>(slot) + g_cache.batteryOff);
    }
    UE_LOGI("flashlight_setup: post-state: hasFlashlight=%d battery=%.2f -- ready=%d",
            nowHasFlashlight ? 1 : 0, nowBattery,
            (nowHasFlashlight && nowBattery > 1.f) ? 1 : 0);
    return nowHasFlashlight && nowBattery > 1.f;
}

// Raised by the session at a milestone, so no tick finds the moment. Every milestone that follows a world coming up
// (the host's, a client's first and every later one after a world change or a rejoin, the join's end, a solo load)
// lights the flashlight again; the apply posts to the game thread, since the solo milestone is said from a worker.
void OnMilestone(const char* milestone) {
    if (!Enabled() || !milestone) return;
    static const char* const kLightMilestones[] = {"hosting", "world-ready", "joined", "solo-world"};
    for (const char* m : kLightMilestones) {
        if (std::strcmp(milestone, m) != 0) continue;
        const std::string why = milestone;
        ue_wrap::game_thread::Post([why] { ApplyLightOn(why.c_str()); });
        return;
    }
}

// The game drains the charge in its own tick (a native write to the save slot, no function and no event), and an
// empty charge switches the light off without a call: so the charge is read on a slow cadence and refilled, which
// keeps the light lit without ever toggling it again.
void Tick() {
    if (!g_rigArmed || !Enabled()) return;
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextTopUpMs) return;
    g_nextTopUpMs = now + kTopUpEveryMs;
    void* mp = coop::players::Registry::Get().Local();
    if (!mp || !EnsureReflectionResolved(mp)) return;
    const float charge = ReadBattery();
    if (charge >= 0.f && charge < kRefillBelow) SetBatteryFull(mp);
}

}  // namespace coop::dev::flashlight_setup
