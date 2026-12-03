// coop/items/item_contents_seams.cpp -- the host's seams that seed and end entries of coop/items/item_contents: a judged take, a
// profile that arrived, an accepted birth, a container's take, the record gate of the counted classes and the profile store's
// amender. See item_contents.h.

#include "item_contents_internal.h"

#include "coop/items/item_contents.h"

#include "coop/items/inventory_wire.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/player_profile_store.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_record_gates.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"

#include <cmath>
#include <set>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::item_contents {
namespace detail {
namespace {

namespace N  = coop::net;
namespace SR = ue_wrap::save_record;
namespace PS = coop::player_profile_store;

constexpr float kSlack = 0.01f;   // float noise on a comparison of two numbers
bool g_registered = false;

// The base a carried item of this row is asked under: a gas can's is the plain can's class, and every can below it counts.
const wchar_t* CarriedBase(const ClassRow& row) { return row.kind == Kind::GasCan ? L"prop_gascan_C" : row.cls; }

// ---- 3a: a take the host judged ----

// What the host's copy held at the moment a granted take (the pocket or the hand) went to destroy it.
struct Take {
    bool valid = false;
    uint8_t slot = 0;
    std::wstring key;
    const ClassRow* row = nullptr;
    float value = 0.f;
};
Take g_take;

void OnJudgedDestroy(int slot, N::PropActFamily family, coop::element::ElementId, void* actor, const std::wstring& key,
                     bool destroyed, coop::remote_prop::JudgedPhase phase) {
    if (!IsHost() || (family != N::PropActFamily::Pocket && family != N::PropActFamily::Hold)) return;
    if (slot < 1 || slot >= N::kMaxPeers) return;
    if (phase == coop::remote_prop::JudgedPhase::Before) {
        g_take = Take{};
        const ClassRow* const row = actor ? RowOfActor(actor) : nullptr;
        float value = 0.f;
        if (!row || key.empty() || key == L"None" || !ReadActor(actor, *row, value) || !Plausible(value)) return;
        g_take = Take{true, static_cast<uint8_t>(slot), key, row, value};
        return;
    }
    const Take t = g_take;
    g_take = Take{};
    if (!t.valid || !destroyed || t.slot != slot || t.key != key) return;
    const std::string& guid = GuidOf(t.slot);
    if (guid.empty()) return;
    // [dev] the handover drill's red: an entry that is there already is kept, as if the drop had not ended it.
    if (Red("keep_at_drop") && LookupAny(key)) return;
    if (!Place(guid, key, *t.row, t.value)) return;
    ++MutableCounts().seededObserved;
    UE_LOGI("item_contents: slot %u took '%ls' (%ls) from the host's world: %.1f is the host's count", static_cast<unsigned>(slot),
            key.c_str(), t.row->cls, static_cast<double>(t.value));
    SeedSettled(t.slot, key);
}

// ---- 3b: a profile that arrived ----

// The refusals a client's profile repeats every blob (a squat, another player's key), each said once per (GUID, key); the latch
// is capped, since a forged key is the client's to vary.
constexpr size_t kMaxRefusalsSaid = 1024;
std::set<std::pair<std::string, std::wstring>> g_refusalSaid;
bool FirstRefusal(const std::string& guid, const std::wstring& key) {
    if (g_refusalSaid.size() >= kMaxRefusalsSaid) g_refusalSaid.clear();
    return g_refusalSaid.emplace(guid, key).second;
}

// Whether a prop of the host's world holds `key`, as the key index stands (SeedRecords caught it up once for the blob).
bool LiveInWorld(const std::wstring& key) {
    void* actor = nullptr;
    return coop::prop_key_index::ResolveInNow(coop::prop_key_index::Lane::Prop, key, &actor) ==
           coop::prop_key_index::Read::Hit;
}

// Seeds one record of a profile: a counted class, a key with no entry, no live prop of the host's world under it, no other
// GUID's entry, the number bounded to the class maximum (a key that left the GUID's profile comes back at the number it left
// with). Sets `added` when it seeded.
void SeedClaim(const std::string& guid, const SR::SaveRecord& rec, uint8_t slot, Source source, bool& added) {
    const ClassRow* const row = RowOfClass(rec.className);
    if (!row || rec.key.empty() || rec.key == L"None") return;
    float claimed = 0.f;
    if (!ReadRecord(rec, *row, claimed) || !Plausible(claimed)) return;
    if (Entry* const have = Lookup(guid, rec.key)) {
        // An entry that stands is never overwritten; [dev] the join drill's red lets the blob's claim replace it.
        if (Red("claim_overrides")) have->value = Bound(*have->row, claimed);
        return;
    }
    // A key live in the host's world is the world's: a client's profile naming it is a squat on a prop it does not own.
    if (!Red("squat_off") && LiveInWorld(rec.key)) {
        ++MutableCounts().seedRefusedSquat;
        if (FirstRefusal(guid, rec.key))
            UE_LOGW("item_contents: slot %u's profile names '%ls', a prop live in the host's world -- it seeds nothing (said once)",
                    static_cast<unsigned>(slot), rec.key.c_str());
        return;
    }
    const bool bounded = claimed > row->max || claimed < 0.f;
    const Add r = Insert(guid, rec.key, *row, claimed, source);
    if (r == Add::Foreign) {
        ++MutableCounts().seedRefusedOwner;
        if (FirstRefusal(guid, rec.key))
            UE_LOGW("item_contents: slot %u's profile names '%ls', which another player owns -- it seeds nothing (said once)",
                    static_cast<unsigned>(slot), rec.key.c_str());
        return;
    }
    if (r != Add::Added) return;
    added = true;
    if (source == Source::Observed) ++MutableCounts().seededObserved;
    else ++MutableCounts().seededClaimed;
    Entry* const e = Lookup(guid, rec.key);
    if (!e) return;
    // The number the entry took is the claim bounded, or, for a key that left and came back, the one it left with.
    const bool stood = std::fabs(e->value - Bound(*row, claimed)) > kSlack;
    if (!bounded && !stood) return;
    if (bounded) ++MutableCounts().seedBounded;
    if (bounded && Red("seed_unbounded")) {   // [dev] the firstjoin drill's red: the claim stands as it came
        e->value = claimed;
        return;
    }
    if (bounded)
        UE_LOGW("item_contents: slot %u's '%ls' claimed %.1f, past its class's %.0f -- the count starts at %.1f", static_cast<unsigned>(slot),
                rec.key.c_str(), static_cast<double>(claimed), static_cast<double>(row->max), static_cast<double>(e->value));
    else
        UE_LOGW("item_contents: slot %u's '%ls' claimed %.1f; the host counts %.1f for it", static_cast<unsigned>(slot),
                rec.key.c_str(), static_cast<double>(claimed), static_cast<double>(e->value));
    SendSet(slot, rec.key, e->value);
}

// Whether a record of the profile is a counted class.
bool AnyTableRecord(const coop::player_profile::Profile& p) {
    for (const SR::SaveRecord& r : p.items.inventory)
        if (RowOfClass(r.className)) return true;
    for (const auto& h : p.items.hold)
        if (RowOfClass(h.data.className)) return true;
    return false;
}

// Every counted record of `p` seeds as `source` says. The key index is caught up once for the profile, and each key is read
// as it stands. True when an entry was added.
bool SeedRecords(const std::string& guid, uint8_t slot, const coop::player_profile::Profile& p, Source source) {
    coop::prop_key_index::CatchUp();
    bool added = false;
    for (const SR::SaveRecord& r : p.items.inventory) SeedClaim(guid, r, slot, source, added);
    for (const auto& h : p.items.hold) SeedClaim(guid, h.data, slot, source, added);
    return added;
}

void OnProfileArrived(uint8_t slot, const std::string& guid, PS::PutOutcome outcome, const std::vector<uint8_t>& blob) {
    if (!IsHost()) return;
    const bool seeds = outcome == PS::PutOutcome::Stored || outcome == PS::PutOutcome::Same;
    SetUnseedable(slot, !seeds);
    if (!seeds) return;
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p)) return;
    // The wire holds no class index to read ahead of the parse: the scan follows it. A profile with no counted record and a
    // GUID with no entry has nothing to seed and nothing to end.
    const bool any = AnyTableRecord(p);
    if (!any && !HasEntries(guid)) return;
    std::unordered_set<std::wstring> present;
    const auto note = [&](const SR::SaveRecord& r) {
        if (RowOfClass(r.className) && !r.key.empty() && r.key != L"None") present.insert(r.key);
    };
    for (const SR::SaveRecord& r : p.items.inventory) note(r);
    for (const auto& h : p.items.hold) note(h.data);
    // An entry whose key is no longer in the profile is a tombstone (the held item's key is the hand's, so it stays).
    TombstoneAbsent(guid, present, coop::hand_record_sync::HeldKey(slot));
    if (any && SeedRecords(guid, slot, p, Source::Claimed)) DrainPour(slot);
}

// ---- the drop: the entry written into the host's copy, ended at the record's answer ----

void OnBirthAccepted(uint8_t slot, coop::prop_drop_intent::BirthSource, const std::wstring& key, const std::wstring&,
                     void* actor) {
    if (!IsHost()) return;
    const std::string* owner = nullptr;
    Entry* const e = LookupAny(key, &owner);
    if (!e || !actor) return;
    if (!owner || *owner != GuidOf(slot)) return;   // another GUID's key: the drop-intent judge refused it before the birth
    if (!WriteActor(actor, *e->row, e->value)) {
        UE_LOGW("item_contents: the host's copy of dropped '%ls' did not take its count %.1f", key.c_str(),
                static_cast<double>(e->value));
        return;
    }
    ++MutableCounts().dropWritten;
    // [dev] the dropforge drill's red: the entry ends with the birth, before the record that follows it is judged.
    if (Red("release_early")) {
        Release(std::string(*owner), key);
        return;
    }
    // [dev] the handover drill's red: the entry outlives its drop.
    if (Red("keep_at_drop")) return;
    e->dropped = true;
    e->releaseAtMs = N::NowMs() + kDropAnswerMs;
}

// ---- the record gate of the counted classes ----

bool SendRow(int slot, void* actor) {
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    return SessionNow() && !key.empty() && coop::prop_save_data::PublishToSlot(SessionNow(), slot, actor, key);
}

// A dropped, released or carried record whose number is past what the host counts is refused whole, and the sender is sent the
// host's row. What it is held to: the entry of its key, else, when the sender carries the prop, the host's own copy of it, else
// the class (a prop the host has nothing to say of is held to what its class can hold, never to an unbounded number).
bool Judge(void* actor, uint8_t slot, const SR::SaveRecord& rec) {
    const ClassRow* const row = RowOfActor(actor);
    if (!row) return true;
    const std::wstring key = ue_wrap::prop::GetKeyString(actor);
    const std::string* owner = nullptr;
    Entry* const e = LookupAny(key, &owner);
    float bound = 0.f;
    bool classOnly = false;
    if (e) {
        bound = e->value;
    } else if (!Red("carried_off") && actor == coop::remote_prop::CarriedActorOfClassA(slot, CarriedBase(*row))) {
        if (!ReadActor(actor, *row, bound)) return true;
    } else {
        bound = row->max;
        classOnly = true;
    }
    float claimed = 0.f;
    if (!ReadRecord(rec, *row, claimed) || !Plausible(claimed) || claimed > bound + kSlack || (classOnly && claimed < 0.f)) {
        ++MutableCounts().gateRefused;
        UE_LOGW("item_contents: slot %u's record of '%ls' (%ls) says %.1f; the host %s %.1f -- refused whole",
                static_cast<unsigned>(slot), key.c_str(), row->cls, static_cast<double>(claimed),
                classOnly ? "allows at most" : "counts", static_cast<double>(bound));
        if (e && e->dropped && owner) EndDrop(std::string(*owner), key);   // answered: the entry ends with it, its number kept
        if (!coop::prop_record_gates::RefuseAndAnswer(actor, slot, key, &SendRow) && FirstRowRefusal(slot))
            UE_LOGW("item_contents: the host's row for '%ls' was not sent back to slot %u (said once per sender)", key.c_str(),
                    static_cast<unsigned>(slot));
        return false;
    }
    ++MutableCounts().gateAllowed;
    if (e && e->dropped && owner) EndDrop(std::string(*owner), key);   // the record is answered: the entry ends, its number kept
    return true;
}

// ---- the amender: the stored profile learns the host's numbers where its bytes leave the store ----

bool Amend(const std::string& guid, std::vector<uint8_t>& blob) {
    if (Red("amend_off")) return false;
    if (!HasEntries(guid)) return false;   // nothing counted for this GUID: its bytes leave as they are, unparsed
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p)) return false;
    bool changed = false;
    // A counted record whose key has an entry takes the host's number.
    auto& inv = p.items.inventory;
    const auto amendRecord = [&](SR::SaveRecord& rec) {
        const ClassRow* const row = RowOfClass(rec.className);
        const Entry* const e = row ? Lookup(guid, rec.key) : nullptr;
        float have = 0.f;
        if (!e || !ReadRecord(rec, *row, have) || have == e->value) return;
        WriteRecord(rec, *row, e->value);
        changed = true;
    };
    for (SR::SaveRecord& r : inv) amendRecord(r);
    for (auto& h : p.items.hold) amendRecord(h.data);
    if (!changed) return false;
    blob = coop::inventory_wire::Serialize(p);
    ++MutableCounts().amended;
    return true;
}

}  // namespace

void InstallSeams(N::Session*) {
    if (g_registered) return;
    g_registered = true;
    if (!coop::remote_prop::SubscribeJudgedDestroy(&OnJudgedDestroy))
        UE_LOGE("item_contents: the judged-destroy table is full -- a take of a counted item seeds nothing");
    if (!coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirthAccepted))
        UE_LOGE("item_contents: the birth table is full -- a drop's count is not written into the host's copy");
    if (!coop::player_inventory_sync::SubscribeProfileArrived(&OnProfileArrived))
        UE_LOGE("item_contents: the profile table is full -- a joiner's items seed nothing");
    if (!PS::SetAmender(&Amend)) UE_LOGE("item_contents: the profile store refused the amender -- its blobs keep the client's numbers");
    if (!PS::SubscribeWorldChanged(&OnWorldChanged))
        UE_LOGE("item_contents: the store's world-change table is full -- entries outlive the world they belong to");
    for (const wchar_t* cls : {L"prop_gascan_C", L"prop_cementBag_C", L"prop_concreteBucket_C"})
        coop::prop_record_gates::RegisterIntentRecordGate(cls, &Judge);
}

void OnWorldChanged(uint32_t) {
    ClearAll();
    g_refusalSaid.clear();
}

}  // namespace detail

void SeedFromStoredProfile(uint8_t slot, const std::string& guid, const std::vector<uint8_t>& blob) {
    if (!detail::IsHost() || guid.empty()) return;
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p) || !detail::AnyTableRecord(p)) return;
    if (detail::SeedRecords(guid, slot, p, Source::Observed)) detail::DrainPour(slot);
}

void SeedFromContainerTake(uint8_t slot, const ue_wrap::save_record::SaveRecord& record) {
    if (!detail::IsHost()) return;
    const detail::ClassRow* const row = detail::RowOfClass(record.className);
    float value = 0.f;
    if (!row || record.key.empty() || record.key == L"None" || !detail::ReadRecord(record, *row, value) ||
        !detail::Plausible(value))
        return;
    const std::string& guid = detail::GuidOf(slot);
    if (guid.empty() || !detail::Place(guid, record.key, *row, value)) return;
    ++detail::MutableCounts().seededObserved;
    UE_LOGI("item_contents: slot %u took '%ls' (%ls) from a container the host holds: %.1f is the host's count",
            static_cast<unsigned>(slot), record.key.c_str(), row->cls, static_cast<double>(value));
    detail::SeedSettled(slot, record.key);
}

namespace dev {
bool AmendRoundTrips(const std::vector<uint8_t>& blob, const char** why) {
    coop::player_profile::Profile p;
    if (!coop::inventory_wire::Deserialize(blob, p)) {
        if (why) *why = "the blob does not parse";
        return false;
    }
    if (coop::inventory_wire::Serialize(p) != blob) {
        if (why) *why = "the parsed blob written back differs from what came in";
        return false;
    }
    return true;
}
}  // namespace dev

}  // namespace coop::item_contents
