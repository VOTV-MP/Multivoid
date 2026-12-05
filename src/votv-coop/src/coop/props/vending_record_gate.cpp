// coop/props/vending_record_gate.cpp -- the record gate on a client's own save record of a vending machine, registered by the
// vending family's install (coop/props/prop_act_vending.cpp).
//
// The prop record lane (coop/props/prop_save_data) covers a vending machine, which no other lane claims, so a client's record of
// its copy (PropSaveDataIntent) would land on the host's machine. A machine is the host's: the host runs the machine's verbs and its
// own ubergraph changes it. The gate refuses any such record from a client, final for that record, whole, so the fields no one
// declares (the prices, the items, the restock flags, the default arrays) stay unforgeable beside the balance and the stock, which
// the state kind owns on every peer. The sender is sent the host's own record of the machine, and the host's state of it, which
// sets its copy right: the state is the only carrier of the balance and the stock, since a record never writes those on a client.

#include "coop/props/prop_act_vending.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_record_gates.h"
#include "coop/props/prop_save_data.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::prop_act_vending::detail {
namespace {

bool g_registered = false;
bool g_rowSaid[coop::net::kMaxPeers] = {};

bool GateOff() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::vending_record_gate_off);
    return s;
}

coop::net::Session* HostSession() {
    coop::net::Session* const s = coop::prop_act_request::internal::LinkedSession();
    return s && s->role() == coop::net::Role::Host ? s : nullptr;
}

// The host's record of the machine, to the sender alone.
bool SendRow(int slot, void* actor) {
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    coop::net::Session* const s = HostSession();
    return s && !key.empty() && coop::prop_save_data::PublishToSlot(s, slot, actor, key);
}

bool Judge(void* actor, uint8_t slot, const ue_wrap::save_record::SaveRecord&) {
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    if (GateOff()) {
        ++Mutable().recordsTaken;
        UE_LOGW("prop_act_vending: vending_record_gate_off -- slot %u's record of %ls is taken without the gate", static_cast<unsigned>(slot),
                key.c_str());
        return true;
    }
    if (++Mutable().recordsRefused <= 6)
        UE_LOGW("prop_act_vending: HOST refused the record of the machine %ls that client slot %u sent: a machine is the host's", key.c_str(),
                static_cast<unsigned>(slot));
    // The host's row could not be put on the wire (a copy with no element id yet, or the transport): said once per sender.
    if (!coop::prop_record_gates::RefuseAndAnswer(actor, slot, key, &SendRow) && slot < coop::net::kMaxPeers && !g_rowSaid[slot]) {
        g_rowSaid[slot] = true;
        UE_LOGW("prop_act_vending: the host's record of %ls was not sent back to slot %u (said once per sender)", key.c_str(),
                static_cast<unsigned>(slot));
    }
    coop::prop_act_state::SendStateTo(slot, actor);   // the balance and the stock a record cannot carry
    return false;
}

}  // namespace

void ForgetRecordGate() {
    for (bool& said : g_rowSaid) said = false;
}

void RegisterRecordGate() {
    if (g_registered) return;
    g_registered = true;
    // The gate is asked for an actor of the class or below, so the soda machine, which derives from prop_vending_C, is covered.
    coop::prop_record_gates::RegisterIntentRecordGate(L"prop_vending_C", &Judge);
}

}  // namespace coop::prop_act_vending::detail
