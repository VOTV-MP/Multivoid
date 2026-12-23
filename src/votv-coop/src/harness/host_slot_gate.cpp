// harness/host_slot_gate.cpp -- see harness/host_slot_gate.h.

#include "harness/host_slot_gate.h"

#include "coop/player_data/slot_lock.h"
#include "coop/player_data/slot_pass.h"
#include "coop/session/shutdown.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <string>

namespace harness::host_slot_gate {

namespace {

// How long another game's move of this slot is waited for before the save counts as hosted there.
constexpr uint32_t kOtherGameWaitMs = 5000;

coop::player_data::SlotLock g_lock;  // the session thread's

}  // namespace

bool Admit(coop::net::Refusal* why) {
    while (!coop::player_data::SlotsSettled()) {
        if (coop::shutdown::IsShuttingDown()) return false;
        ::Sleep(50);
    }
    const std::wstring slot = coop::player_data::HostedSlot();
    if (slot.empty()) return true;
    if (!g_lock.Acquire(std::wstring(), slot, kOtherGameWaitMs)) {
        UE_LOGW("host_slot_gate: another game holds the save '%s' -- not hosted", ue_wrap::log::Text(slot).c_str());
        if (why) *why = {coop::net::EndReason::CouldNotStart, coop::net::kSaveHostedElsewhereDetail};
        return false;
    }
    coop::player_data::MoveOnOpen(slot);
    return true;
}

void Release() { g_lock.Release(); }

}  // namespace harness::host_slot_gate
