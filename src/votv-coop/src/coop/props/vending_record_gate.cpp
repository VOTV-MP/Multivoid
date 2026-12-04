// coop/props/vending_record_gate.cpp -- the record gate on a client's own save record of a vending machine. See
// coop/props/vending_sync.h.
//
// The prop record lane (coop/props/prop_save_data) covers a vending machine, which no other lane claims, so a client's record of
// its copy (PropSaveDataIntent) would land on the host's machine and set its balance and stock. A machine's balance and stock are
// the host's: the host runs the machine's verbs and its own ubergraph changes them. The gate refuses any such record from a
// client, final for that record, and sends the sender the host's own record of the machine, which sets its copy right.

#include "vending_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_record_gates.h"
#include "coop/props/prop_save_data.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::vending_sync::detail {
namespace {

bool g_registered = false;
bool g_rowSaid[coop::net::kMaxPeers] = {};

bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::vending_record_gate_off);
    return s;
}

// The host's record of the machine, to the sender alone.
bool SendRow(int slot, void* actor) {
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    return IsHost() && !key.empty() && coop::prop_save_data::PublishToSlot(g_session, slot, actor, key);
}

bool Judge(void* actor, uint8_t slot, const ue_wrap::save_record::SaveRecord&) {
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    if (GateOff()) {
        ++g_counts.recordsTaken;
        UE_LOGW("vending_sync: vending_record_gate_off -- slot %u's record of %ls is taken without the gate", static_cast<unsigned>(slot),
                key.c_str());
        return true;
    }
    if (++g_counts.recordsRefused <= 6)
        UE_LOGW("vending_sync: HOST refused the record of the machine %ls that client slot %u sent: a machine's balance and stock are "
                "the host's", key.c_str(), static_cast<unsigned>(slot));
    // The host's row could not be put on the wire (a copy with no element id yet, or the transport): said once per sender.
    if (!coop::prop_record_gates::RefuseAndAnswer(actor, slot, key, &SendRow) && slot < coop::net::kMaxPeers && !g_rowSaid[slot]) {
        g_rowSaid[slot] = true;
        UE_LOGW("vending_sync: the host's record of %ls was not sent back to slot %u (said once per sender)", key.c_str(),
                static_cast<unsigned>(slot));
    }
    return false;
}

}  // namespace

void RegisterRecordGate() {
    if (g_registered) return;
    g_registered = true;
    // The gate is asked for an actor of the class or below, so the soda machine, which derives from prop_vending_C, is covered.
    coop::prop_record_gates::RegisterIntentRecordGate(L"prop_vending_C", &Judge);
}

}  // namespace coop::vending_sync::detail
