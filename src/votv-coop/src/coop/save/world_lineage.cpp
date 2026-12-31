// coop/save/world_lineage.cpp -- see coop/save/world_lineage.h.

#include "coop/save/world_lineage.h"

#include "coop/net/session.h"
#include "coop/save/save_block.h"  // MirrorWorldIsCurrent
#include "ue_wrap/actors/inventory.h"  // ResolveSaveSlot: the live world's save object
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_save.h"        // kFreshSlotName
#include "ue_wrap/engine/save_slots_screen.h"  // the game instance's slotName
#include "ue_wrap/engine/world_identity.h"

#include <atomic>

namespace coop::world_lineage {
namespace {

std::atomic<coop::net::Session*> g_session{nullptr};

// Game thread.
State g_state;
ue_wrap::CachedObjRef g_save;  // the save object the state was taken from

// A new world is looked at as it begins play, before a trip can blank the name.
void OnGameplayWorld() noexcept { Observe(); }

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

const State& Observe() {
    UE_ASSERT_GAME_THREAD("world_lineage::Observe");
    static bool listening = false;
    if (!listening) listening = ue_wrap::world_identity::AddGameplayListener(&OnGameplayWorld);

    void* const live = ue_wrap::inventory::ResolveSaveSlot();
    if (live && !g_save.Is(live)) {
        const ue_wrap::save_slots_screen::PlayState play = ue_wrap::save_slots_screen::ReadPlayState();
        if (play.read) {  // not latched until the name reads
            g_save.Set(live);
            g_state.slot = play.slotName;
            if (g_state.slot == ue_wrap::engine::kFreshSlotName) g_state.slot.clear();
            ++g_state.serial;
            UE_LOGI("world_lineage: world %u stands in the save '%s'", g_state.serial,
                    ue_wrap::log::Text(g_state.slot).c_str());
        }
    }

    const coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    const bool client = s && s->running() && s->role() == coop::net::Role::Client;
    g_state.ours = g_state.serial != 0 && g_state.slot.rfind(L"zcoop_", 0) != 0 && !client &&
                   !coop::save_block::MirrorWorldIsCurrent();
    return g_state;
}

void NoteWritten(const std::wstring& slot) {
    UE_ASSERT_GAME_THREAD("world_lineage::NoteWritten");
    g_state.slot = slot;
}

}  // namespace coop::world_lineage
