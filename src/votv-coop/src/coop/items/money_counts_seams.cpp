// coop/items/money_counts_seams.cpp -- what coop/items/money_counts learns from the host's own world, each item read from
// the host's side: a judged take of a world prop (its own name, and a container's money), a committed take from a container,
// a prop a guest's own destroy ends, and an accepted drop's birth, which takes it out. A backpack handed over feeds AddRecord
// from coop/props/pack_handover. A guest's record never makes a prop money, or another money.

#include "money_counts_detail.h"

#include "coop/items/money_counts.h"

#include "money_counts_table.h"

#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"  // kMaxPeers
#include "coop/props/container_contents_io.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_record_gates.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <string>
#include <utility>
#include <vector>

namespace coop::money_counts {
namespace {

namespace N  = coop::net;
namespace SR = ue_wrap::save_record;
namespace ci = ue_wrap::container_inventory;

// What the host's copy held at the moment a granted take (the pocket or the hand) went to destroy it.
struct Take {
    uint8_t slot = 0;
    coop::element::ElementId eid = coop::element::kInvalidId;
    std::vector<std::wstring> names;
};
Take g_take;
bool g_judging = false;  // a judged destroy is running: its own seam counts it

// The money items `actor` is and, for a container, holds.
void ReadWorldProp(void* actor, std::vector<std::wstring>& names) {
    const std::wstring own = detail::MoneyKey(ue_wrap::prop::GetPropNameString(actor));
    if (!own.empty()) names.push_back(own);
    if (!ci::IsContainer(actor) || dev::Red("flat")) return;  // [dev] the flat red: the contents are not read
    void* const inventory = ci::InventoryOf(actor);
    std::vector<SR::SaveRecord> held;
    if (!inventory || !coop::props::container_contents_io::ReadRecords(inventory, held)) return;  // nested contents attached
    for (const SR::SaveRecord& r : held) detail::MoneyNamesOf(r, names);
}

void OnJudgedDestroy(int slot, N::PropActFamily family, coop::element::ElementId eid, void* actor, const std::wstring&,
                     bool destroyed, coop::remote_prop::JudgedPhase phase) {
    g_judging = phase == coop::remote_prop::JudgedPhase::Before;
    if (family != N::PropActFamily::Pocket && family != N::PropActFamily::Hold) return;
    if (slot < 1 || slot >= N::kMaxPeers) return;
    if (phase == coop::remote_prop::JudgedPhase::Before) {
        g_take = Take{static_cast<uint8_t>(slot), eid, {}};
        if (actor) ReadWorldProp(actor, g_take.names);
        return;
    }
    const Take t = std::move(g_take);
    g_take = Take{};
    if (!destroyed || t.slot != slot || t.eid != eid) return;
    for (const std::wstring& name : t.names) Add(t.slot, name, "a take from the world");
}

// A guest's own word ends a prop in the host's world: an item it let go or announced, and took again. No ask judged it, so what
// money the prop is and holds goes to that guest's count here, whichever way the destroy named it.
void OnDestroyHeard(int slot, void* actor) {
    if (g_judging || slot < 1 || slot >= N::kMaxPeers || !actor) return;
    const N::Session* const s = detail::Bound();
    if (!s || s->role() != N::Role::Host) return;
    std::vector<std::wstring> names;
    ReadWorldProp(actor, names);
    for (const std::wstring& name : names) {
        dev::NoteTakeBack();
        // [dev] the noback red: an item let go and taken again is not counted again.
        if (!dev::Red("noback")) Add(static_cast<uint8_t>(slot), name, "an item taken again");
    }
}

bool SendRow(int slot, void* actor) {
    return coop::prop_save_data::PublishToSlot(detail::Bound(), slot, actor, ue_wrap::prop::GetKeyString(actor));
}

// A guest's record for a prop of the host's world names the money that prop is: a prop's money name is the one it was born
// with, which the count answered for.
bool JudgeRecord(void* actor, uint8_t slot, const SR::SaveRecord& record) {
    const std::wstring own = detail::MoneyKey(ue_wrap::prop::GetPropNameString(actor)), said = detail::MoneyKeyOf(record);
    if (own == said) return true;
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    UE_LOGW("money_counts: slot %u's record for key '%ls' names '%ls' where the prop is '%ls' -- not taken",
            static_cast<unsigned>(slot), key.c_str(), said.c_str(), own.c_str());
    coop::prop_record_gates::RefuseAndAnswer(actor, slot, key, &SendRow);
    return false;
}

// The host spawned the prop of an accepted drop intent: a money item is read by the name it has in the host's world.
void OnBirthAccepted(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring&, const std::wstring&, void* actor) {
    Spend(slot, ue_wrap::prop::GetPropNameString(actor), "a drop into the world");
}

}  // namespace

void AddFromContainerTake(uint8_t slot, const SR::SaveRecord& record) {
    SR::SaveRecord copy = record;  // the host's record keeps its own slot index; the copy carries what lies inside
    if (ci::IsContainerRecord(copy)) ci::AttachNested(copy);
    AddRecord(slot, copy, "a take from a container");
}

Announced JudgeAnnounced(uint8_t slot, const std::wstring& key, const std::wstring& name) {
    if (!IsMoneyName(name)) return Announced::Pass;
    if (key.empty() || key == L"None") {
        UE_LOGW("money_counts: slot %u's '%ls' came with no key -- not born", static_cast<unsigned>(slot), name.c_str());
        return Announced::Refused;
    }
    if (coop::prop_key_index::Find(key)) return Announced::Pass;
    return Refuses(slot, name, "an item it holds") ? Announced::Refused : Announced::New;
}

void SpendAnnounced(uint8_t slot, const std::wstring& key, const std::wstring& name) {
    if (coop::prop_key_index::Find(key)) Spend(slot, name, "an item it holds");
}

// Defined here, with the seams it subscribes, so that only this file uses the other. The judged take of a world prop and the
// accepted births of drop intents; each subscription is taken once.
void Install(coop::net::Session* session) {
    detail::Bind(session);
    coop::remote_prop::SubscribeJudgedDestroy(&OnJudgedDestroy);
    coop::remote_prop::AddDestroyListener(&OnDestroyHeard);
    coop::prop_record_gates::RegisterIntentRecordGate(L"prop_C", &JudgeRecord);
    coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirthAccepted);
}

}  // namespace coop::money_counts
