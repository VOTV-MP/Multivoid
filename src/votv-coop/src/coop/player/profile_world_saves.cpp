// coop/player/profile_world_saves.cpp -- see coop/player/profile_world_saves.h.

#include "coop/player/profile_world_saves.h"

#include "coop/items/player_profile_notices.h"  // the host's lines about the stored inventories
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/save/world_lineage.h"  // which save file the live world stands in, and whether it is this process's
#include "coop/session/shutdown.h"    // the process's orderly end
#include "ue_wrap/actors/inventory.h"   // ResolveSaveSlot, the live world's save object
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_capture.h"  // the moment the world is gathered into the save object
#include "ue_wrap/engine/save_to_slot_hook.h"  // the moment the world is saved

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cwchar>
#include <string>

namespace coop::profile_world_saves {
namespace {

using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

// The count a reader waits on rising (Written). Game thread.
uint32_t g_worldSavesWritten = 0;

// The game is gathering the world into its save object (ue_wrap/engine/save_capture: its own save, or a join capture). The
// profiles as they stand now are the ones consistent with that world.
bool g_gatherSeen = false;  // since the last world save
void OnWorldGather() {
    if (!coop::world_lineage::Observe().ours) return;
    g_gatherSeen = true;
    coop::player_profile_store::MarkWorldGathered();
}

// The engine reported a world save written (ue_wrap/engine/save_to_slot_hook; the thread that saved, which is the game
// thread). Only THE world counts: the live save object of a world of this process's own, under a slot name of the game's.
// The save-slot menu writes regenerated and copied save objects, and the join capture writes the live one to a zcoop_
// scratch slot; neither is a moment the world on disk changed.
void OnWorldSaveWritten(void* saveObject, const wchar_t* slotName) {
    if (std::wcsncmp(slotName, L"zcoop_", 6) == 0 || !coop::world_lineage::Observe().ours) return;
    if (void* live = ue_wrap::inventory::ResolveSaveSlot(); saveObject != live) {
        // The save-slot menu writes save objects of its own; a mismatch that is NOT that would be a
        // stale gamemode behind the resolver, and a cut skipped for it must be visible.
        UE_LOGI("player_inventory: a world save of %p to '%s' is not the live world's save object "
                "(%p) -- no profiles cut", saveObject, ue_wrap::log::Text(slotName).c_str(), live);
        return;
    }
    // No gather seen since the last save: either the game's event gate skipped it, and then the
    // file holds the last gather's world and what was set aside THEN is what belongs beside it --
    // or the gather watch is not standing, and then a save with no event on did gather. Only a
    // positive "no event" is that second case; "cannot ask" writes nothing newer.
    if (!g_gatherSeen && coop::player_profile_store::AnythingPending() &&
        ue_wrap::save_capture::GameEventState() == ue_wrap::save_capture::EventState::Off) {
        UE_LOGW("player_inventory: the world was saved with no gather seen and no event on "
                "-- the gather watch is not standing; taking the profiles as of now");
        coop::player_profile_store::MarkWorldGathered();
    }
    g_gatherSeen = false;
    const Clock::time_point t0 = Clock::now();
    const size_t n = coop::player_profile_store::CutToDisk(slotName);
    UE_LOGI("player_inventory: the world was saved to '%s' -- %zu changed profile(s) cut to "
            "disk with it in %lld us", ue_wrap::log::Text(slotName).c_str(), n, static_cast<long long>(
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count()));
    ++g_worldSavesWritten;
}

// The process's orderly end: what a save froze and could not write is tried once more. An end that starts off the game
// thread leaves it, the store being that thread's.
void OnProcessEnd() {
    if (ue_wrap::game_thread::IsGameThread()) coop::player_profile_store::Flush();
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::world_lineage::Install(session);
    ue_wrap::save_to_slot_hook::AddWritten(&OnWorldSaveWritten);
    ue_wrap::save_capture::SetWorldGatherHook(&OnWorldGather);
    coop::shutdown::AtProcessEnd(&OnProcessEnd);
}

void Tick() {
    // The game's own saves have to be seen from the first one, session or not. The classes the hook and the watch stand on
    // load with a world; the watch is tried at 1 Hz, and the wrapper makes a failure that cannot heal final.
    static bool s_saveHook = false;
    if (!s_saveHook) s_saveHook = ue_wrap::save_to_slot_hook::Install();
    static bool s_gatherWatch = false;
    static Clock::time_point s_nextTry{};
    if (!s_gatherWatch) {
        const Clock::time_point now = Clock::now();
        if (now >= s_nextTry) {
            s_nextTry = now + std::chrono::seconds(1);
            s_gatherWatch = ue_wrap::save_capture::InstallGatherWatch();
        }
    }

    coop::player_profile_store::Tick();

    switch (coop::player_profile_store::TakeStorageNews()) {
    case coop::player_profile_store::Storage::NotStored: coop::player_profile_notices::SayNotStored(); break;
    case coop::player_profile_store::Storage::Stored: coop::player_profile_notices::SayStored(); break;
    case coop::player_profile_store::Storage::Quiet: break;
    }

    // A set taken from another save is told once a host session runs, in whatever run it was taken.
    if (!coop::player_profile_store::HasAdoptionNews()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    std::wstring from;
    if (coop::player_profile_store::TakeAdoptionNews(from)) coop::player_profile_notices::SayAdopted(from);
}

uint32_t Written() { return g_worldSavesWritten; }

}  // namespace coop::profile_world_saves
