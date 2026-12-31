// coop/player/profile_world_saves.cpp -- see coop/player/profile_world_saves.h.

#include "coop/player/profile_world_saves.h"

#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "ue_wrap/actors/inventory.h"   // ResolveSaveSlot, the hosted world's save object
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_capture.h"  // the moment the world is gathered into the save object
#include "ue_wrap/engine/save_to_slot_hook.h"  // the moment the host's world is saved

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cwchar>

namespace coop::profile_world_saves {
namespace {

using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

// Host: the count a reader waits on rising (Written). Game thread.
uint32_t g_worldSavesWritten = 0;

// Host: the game is gathering the world into its save object (ue_wrap/engine/save_capture: its own
// save, or a join capture). The profiles as they stand now are the ones consistent with that
// world.
bool g_gatherSeen = false;  // since the last world save
void OnWorldGather() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    g_gatherSeen = true;
    coop::player_profile_store::MarkWorldGathered();
}

// Host: the engine reported a world save written (ue_wrap/engine/save_to_slot_hook; the thread
// that saved, which is the game thread). Only THE world counts: the live save object, under a slot
// name of the game's own. The save-slot menu writes regenerated and copied save objects, and the
// join capture writes the live one to a zcoop_ scratch slot; neither is a moment the host's world
// on disk changed.
void OnWorldSaveWritten(void* saveObject, const wchar_t* slotName) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    if (std::wcsncmp(slotName, L"zcoop_", 6) == 0) return;
    if (void* live = ue_wrap::inventory::ResolveSaveSlot(); saveObject != live) {
        // The save-slot menu writes save objects of its own; a mismatch that is NOT that would be a
        // stale gamemode behind the resolver, and a cut skipped for it must be visible.
        UE_LOGI("player_inventory: a world save of %p to '%s' is not the hosted world's save object "
                "(%p) -- no profiles cut", saveObject, ue_wrap::log::Text(slotName).c_str(), live);
        return;
    }
    // No gather seen since the last save: either the game's event gate skipped it, and then the
    // file holds the last gather's world and what was set aside THEN is what belongs beside it --
    // or the gather watch is not standing, and then a save with no event on did gather. Only a
    // positive "no event" is that second case; "cannot ask" writes nothing newer.
    if (!g_gatherSeen && coop::player_profile_store::AnythingPending() &&
        ue_wrap::save_capture::GameEventState() == ue_wrap::save_capture::EventState::Off) {
        UE_LOGW("player_inventory: the host's world was saved with no gather seen and no event on "
                "-- the gather watch is not standing; taking the profiles as of now");
        coop::player_profile_store::MarkWorldGathered();
    }
    g_gatherSeen = false;
    const Clock::time_point t0 = Clock::now();
    const size_t n = coop::player_profile_store::CutToDisk(slotName);
    UE_LOGI("player_inventory: the host's world was saved to '%s' -- %zu changed profile(s) cut to "
            "disk with it in %lld us", ue_wrap::log::Text(slotName).c_str(), n, static_cast<long long>(
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count()));
    ++g_worldSavesWritten;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    ue_wrap::save_to_slot_hook::AddWritten(&OnWorldSaveWritten);
    ue_wrap::save_capture::SetWorldGatherHook(&OnWorldGather);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    // Host: the game's own saves have to be seen from the first one, with or without a client
    // connected. 1 Hz until it stands; the classes it stands on load with the world, and the
    // wrapper makes a failure that cannot heal final.
    if (s && s->running() && s->role() == coop::net::Role::Host) {
        static bool s_gatherWatch = false;
        static Clock::time_point s_nextTry{};
        if (!s_gatherWatch) {
            const Clock::time_point now = Clock::now();
            if (now >= s_nextTry) {
                s_nextTry = now + std::chrono::seconds(1);
                s_gatherWatch = ue_wrap::save_capture::InstallGatherWatch();
            }
        }
    }
}

uint32_t Written() { return g_worldSavesWritten; }

}  // namespace coop::profile_world_saves
