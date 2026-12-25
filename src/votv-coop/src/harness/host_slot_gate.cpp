// harness/host_slot_gate.cpp -- see harness/host_slot_gate.h.

#include "harness/host_slot_gate.h"

#include "coop/save/slot_lock.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace harness::host_slot_gate {

namespace {

coop::slot_lock::SlotLock g_lock;  // the session thread's

}  // namespace

bool Admit(coop::net::Refusal* why) {
    const std::wstring slot = coop::slot_lock::HostedSlot();
    if (slot.empty()) return true;
    if (!g_lock.Acquire(std::wstring(), slot, 0)) {
        UE_LOGW("host_slot_gate: another game holds the save '%s' -- not hosted", ue_wrap::log::Text(slot).c_str());
        if (why) *why = {coop::net::EndReason::CouldNotStart, coop::net::kSaveHostedElsewhereDetail};
        return false;
    }
    return true;
}

void Release() { g_lock.Release(); }

}  // namespace harness::host_slot_gate
