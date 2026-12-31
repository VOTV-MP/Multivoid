// coop/player/profile_world_saves.cpp -- see coop/player/profile_world_saves.h.

#include "coop/player/profile_world_saves.h"

#include "coop/items/player_profile_notices.h"  // the host's lines about the stored inventories
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/save/world_lineage.h"  // which save file the live world stands in, and whether it is this process's
#include "coop/session/shutdown.h"    // the process's orderly end
#include "ue_wrap/actors/inventory.h"   // ResolveSaveSlot, the live world's save object
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"       // FString
#include "ue_wrap/core/reflection_props.h"  // ParamOffset
#include "ue_wrap/core/script_gate.h"      // the watch on the save list's Duplicate
#include "ue_wrap/engine/save_capture.h"  // the moment the world is gathered into the save object
#include "ue_wrap/engine/save_to_slot_hook.h"  // the moment the world is saved
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cwchar>
#include <string>

namespace coop::profile_world_saves {
namespace {

using Clock = std::chrono::steady_clock;
namespace GT = ue_wrap::game_thread;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

// The game's save list copies a save with saveSlot_C::duplicate(name): it loads the named save and writes that copy under
// another name. The press of its button is what the event dispatcher sees.
UE_FACT_FN(kRowDuplicate, "profile_world_saves", L"saveSlot_C", L"duplicate", Declared);
UE_FACT_FN(kRowDuplicatePress, "profile_world_saves", L"ui_saveSlots_C",
           L"BndEvt__umg_saveSlots_button_duplicate_K2Node_ComponentBoundEvent_12_OnButtonClickedEvent__DelegateSignature",
           Declared);
constexpr int kDuplicateTag = 0x44555053;  // 'DUPS'

// The duplicate under way: its function, and the save it copies. Game thread.
void* g_duplicateFn = nullptr;
std::wstring g_duplicateSource;
bool g_pressHolds = false;  // the press holds the script gate
void* g_pressFn = nullptr;  // the stub the observers are registered on, to unregister it when the class is unlisted

sg::Verdict OnDuplicatePre(const sg::Call& c) {
    static R::ParamOffset sName{L"name"};
    const int32_t off = sName.Of(c.function);
    const auto* name = off >= 0 && c.locals ? reinterpret_cast<const R::FString*>(c.locals + off) : nullptr;
    g_duplicateSource = name && name->Data && name->Num > 1 ? std::wstring(name->Data) : std::wstring();
    g_duplicateFn = c.function;
    return sg::Verdict::Run;
}

// The script gate runs only while something holds it, and the save list is mostly pressed with no session: the press
// holds it for its own length, so the watch sees the duplicate inside it.
void OnDuplicatePressPre(void*, void*, void*) {
    if (g_pressHolds) return;
    sg::Acquire("the save list's Duplicate");
    g_pressHolds = true;
}

void OnDuplicatePressPost(void*, void*, void*) {
    if (!g_pressHolds) return;
    g_pressHolds = false;
    sg::Release("the save list's Duplicate");
}

bool OnSaveListReady(void*, void* const* classes) {
    const ue_wrap::facts::Resolved press = ue_wrap::facts::ResolveOn(kRowDuplicatePress, classes[0]);
    if (!press || !GT::RegisterPreObserver(press, &OnDuplicatePressPre) ||
        !GT::RegisterPostObserver(press, &OnDuplicatePressPost)) {
        if (press) GT::UnregisterObservers(press.Fn(), &OnDuplicatePressPre);
        UE_LOGE("player_inventory: the save list's Duplicate could not be observed -- the copy of a save gets no "
                "stored inventories of its own until it is loaded");
        return false;
    }
    g_pressFn = press.Fn();
    return true;
}

void OnSaveListGone(void*) {
    if (g_pressFn) {
        GT::UnregisterObservers(g_pressFn, &OnDuplicatePressPre);
        GT::UnregisterObservers(g_pressFn, &OnDuplicatePressPost);
    }
    g_pressFn = nullptr;
    OnDuplicatePressPost(nullptr, nullptr, nullptr);
}

// The watch on the duplicate itself once the gate is up, and the press observers once the save list's class is listed.
void InstallDuplicate() {
    static bool s_watched = false;
    if (!s_watched && sg::IsInstalled()) {
        s_watched = true;
        if (!sg::WatchName(kRowDuplicate, kDuplicateTag, &OnDuplicatePre, nullptr))
            UE_LOGE("player_inventory: the watch on the game's duplicate was refused");
    }
    static bool s_observed = false;
    if (!s_observed) {
        static const wchar_t* const kNames[] = {L"ui_saveSlots_C"};
        // Null when the index refused the listener this call: asked again from a later tick.
        s_observed = ue_wrap::class_ready::Watch(kNames, 1, &OnSaveListReady, &OnSaveListGone, nullptr) != nullptr;
    }
}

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
    if (std::wcsncmp(slotName, L"zcoop_", 6) == 0) return;
    // A write made inside the game's duplicate is a copy of the save it was given, under the name written now. The copy
    // is no write of the live world, whose lineage does not move.
    if (g_duplicateFn && sg::IsBodyActive(g_duplicateFn)) {
        if (!g_duplicateSource.empty()) coop::player_profile_store::DuplicateSlot(g_duplicateSource, slotName);
        return;
    }
    if (!coop::world_lineage::Observe().ours) return;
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

    InstallDuplicate();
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
