// coop/props/container_act_host_put.cpp -- the host's half of a put from a record: the judge of a PutRecord request (its
// inputs and its order), the reservation a grant opens, and the handling of a reservation's late commit. The queue,
// the holds' ends and the take are container_act_host.cpp's; what the two share is container_act_host_internal.h.

#include "coop/props/container_act_host.h"
#include "coop/props/container_act_host_internal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/items/money_counts.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/props/container_act_wire.h"
#include "coop/props/prop_record_wire.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/container_record_edit.h"
#include "coop/props/container_slice_wire.h"
#include "coop/props/record_feeder.h"
#include "coop/requester_feedback/requester_feedback.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <string>
#include <utility>
#include <vector>

namespace coop::props::container_act_host {
namespace {

namespace cas = coop::props::container_act_state;
namespace cre = coop::props::container_record_edit;
namespace caw = coop::props::container_act_wire;
namespace prw = coop::props::prop_record_wire;
namespace cr  = coop::props::container_reach;
namespace csw = coop::props::container_slice_wire;
namespace ci  = ue_wrap::container_inventory;
namespace pg  = ue_wrap::prop_gather;
namespace SR  = ue_wrap::save_record;

// The put drill's reds (dev:: below): inert unless a drill calls them, reset at the session's end.
bool g_noReservation = false;   // a put's grant opens no hold
bool g_noLapse = false;         // a sender is never slowed
bool g_countJudged = false;     // the judgements of each slot's latest put head are counted
dev::PutJudged g_judged[coop::net::kMaxPeers];
dev::PutDecisionObserver g_decisionObserver = nullptr;   // told every put head's final verdict (bulk_record_drill's bigput)

// The red of bulk_record_drill's bigput (put_chunk_ceiling): a put's byte fit is the raw chunk ceiling, as it was before a
// slice past it crossed as a bulk stream. Never set in play.
bool PutChunkCeilingRed() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::put_chunk_ceiling);
    return v;
}

// The last host events in order, a fixed ring: the drill judges which of two puts landed first from what the host did,
// not from a count sampled a tick later. `seq` rises from 1 and 0 marks an empty entry.
struct OrderEvent {
    uint32_t seq = 0, eid = 0;
    uint8_t slot = 0;
    bool grant = false;   // a grant sent (or queued); false: a put commit inserted
};
constexpr size_t kOrderRing = 16;
OrderEvent g_order[kOrderRing];
uint32_t g_orderSeq = 0;

// The container's room for one more record of `rec`'s size plus `flagBytes` (the fridge flag the container will add to a
// record asked; none to a record it already stored): the lane's record cap and the slice's byte ceiling, the host's stream
// cap that container_contents_publish enforces on what the container publishes (record_feeder::kMaxRawBytes), not the
// 56 KB chunk ceiling (Ghezra/Multivoid issue 42, issue 47: the drone storage capped a client near 250 records). Done unless
// the container moved under the read; a count past the cap does not read at all, and is the cap. The read is the publish's
// own (neuterNested=true: a nested container's contents ride the slice), so the measured slice is what publishes.
cre::EditResult ReadFit(uint32_t eid, const SR::SaveRecord& rec, size_t flagBytes, bool& countAtCap, bool& bytesOver) {
    countAtCap = bytesOver = false;
    std::vector<SR::SaveRecord> recs;
    const cre::EditResult r = cre::ReadRecords(eid, recs, /*neuterNested=*/true);
    if (r == cre::EditResult::Unreadable) {
        countAtCap = true;
        return cre::EditResult::Done;
    }
    if (r != cre::EditResult::Done) return r;
    countAtCap = recs.size() >= csw::kMaxRecords;
    const size_t ceiling = PutChunkCeilingRed() ? coop::blob_chunks::MaxBlobBytes() : coop::props::record_feeder::kMaxRawBytes;
    bytesOver = csw::SliceBytes(recs) + prw::RecordBytes(rec) + flagBytes > ceiling;
    return cre::EditResult::Done;
}

}  // namespace

namespace detail {

const char* FamilyName(uint8_t family) {
    switch (static_cast<coop::net::ContainerActFamily>(family)) {
        case coop::net::ContainerActFamily::Take:      return "take";
        case coop::net::ContainerActFamily::PutRecord: return "put-record";
        case coop::net::ContainerActFamily::Equip:     return "equip";
    }
    return "unknown";
}

// A put's own terms for `record` into the container `eid`, read in DecidePut's order after the common ones; each read
// stops at the first term that decides. The record is the wire's (a hand item's) or the host's own capture of a world
// prop; `slowable` is false for the latter, which a sender's lapsed reservation does not slow.
// The class resolves through the object index, the resolver the container's own write uses, so a name it cannot
// resolve is refused here and never written as a null class; a forged name costs a hash probe, not an array walk.
void ReadPutInputs(uint8_t slot, uint32_t eid, const SR::SaveRecord& record, bool slowable, internal::PutInputs& p) {
    const internal::Inputs& b = p.base;
    if (!b.worldReady || b.holdsWait || b.reach != cr::Reach::Reached || b.container != internal::Container::Ready)
        return;
    void* const actor = coop::element::LivePropActor(eid);
    ci::PutTerms t{};
    p.termsRead = actor && ci::ReadPutTerms(actor, t);
    if (!p.termsRead) return;
    p.locked = t.locked;
    p.slowed = slowable && !g_noLapse && cas::Live().Slowed(slot, coop::net::NowMs());   // the red: container_act_no_lapse
    if (p.locked || p.slowed) return;
    std::wstring name;
    p.nameOk = prw::PutNameOk(record);
    if (!p.nameOk || !SR::RecordName(record, name)) return;
    void* const cls = ue_wrap::class_resolve::ResolveClass(record.className.c_str(), ue_wrap::prop::PropFamily(),
                                                         ue_wrap::class_resolve::Load::LookupOnly).cls;
    p.classResolved = cls != nullptr;
    p.propClass = SR::IsPropClass(cls);
    if (!p.classResolved || !p.propClass) return;
    // A client's floppy disc has leaf values that are its word, as a carried disc's are: held to what a game disc can
    // hold. `slowable` is false for the host's own capture, which is not bounded (internal::FloppyBoundOk).
    int32_t maxReadWrites = 0;
    // Each disc class's own default bounds it: a zip drive holds 1024, a plain floppy 32 (Ghezra/Multivoid issue 52).
    // The red disc_bound_base: every disc is bounded by the plain floppy's default, so a zip drive is refused.
    static const bool s_boundBase = coop::config::ResolveFlag(coop::config_registry::rows::disc_bound_base);
    void* const boundCls = s_boundBase ? ue_wrap::object_index::ClassByName(L"prop_floppyDisc_C") : cls;
    const bool disc = ue_wrap::floppy_disc::IsDiscClass(cls);
    // A disc whose default does not read has no bound to be held to: refused, never taken unbounded.
    p.leafOk = (!disc || ue_wrap::floppy_disc::ReadDefaultReadWrites(boundCls, maxReadWrites)) &&
               internal::FloppyBoundOk(slowable, disc, record, maxReadWrites);
    if (!p.leafOk) return;
    p.filterRead = ci::FilterHolds(ci::InventoryOf(actor), cls, p.filterHolds);
    if (!p.filterRead || p.filterHolds) return;
    p.mailboxContainer = t.ownerIsMailbox && ci::IsContainerRecord(record);
    if (p.mailboxContainer) return;
    pg::PropDataFlags row{};
    bool found = false;
    p.rowRead = pg::ReadRowFlags(name, row, found);
    if (!p.rowRead) return;
    p.rowRefuses = found && (!row.canCollect || row.heavy);   // a class with no row is collectable, the game's rule
    if (p.rowRefuses) return;
    // The name's volume (a lookup in the game's own table, whatever the container) comes before the container read and
    // its size, which run only when every other term has passed.
    p.infinite = t.infinite;
    p.maxVol = t.maxVol;
    p.currVol = t.currVol;
    p.volumeRead = pg::VolumeOfName(name, p.volume, p.volumeKnown);
    if (!p.volumeRead || !p.volumeKnown || (!t.infinite && p.currVol + p.volume > p.maxVol)) return;
    switch (ReadFit(eid, record, caw::kFridgeElementBytes, p.countAtCap, p.bytesOver)) {
        case cre::EditResult::Done:     break;
        case cre::EditResult::NotReady: p.base.container = internal::Container::NotReady; return;
        default:                        p.base.container = internal::Container::Gone; return;
    }
}

internal::Verdict JudgeAskedPut(coop::net::Session& session, uint8_t slot, const caw::Request& q, internal::PutInputs& pin,
                                Tally& refusal) {
    ReadPutInputs(slot, q.eid, q.record, /*slowable=*/true, pin);
    const internal::Verdict v = internal::DecidePut(pin, &refusal);
    std::wstring name;
    // The count is asked only when every other term passes, so a head that waits says nothing.
    if (v != internal::Verdict::Grant || !SR::RecordName(q.record, name) ||
        !coop::money_counts::Refuses(slot, name, "a put into a container"))
        return v;
    pin.uncounted = true;
    coop::requester_feedback::Deny(session, slot);
    return internal::DecidePut(pin, &refusal);
}

// A put's grant: room is reserved for the asked record and nothing is written. MTA reserves the seat at the request and
// confirms it later (CGame.cpp:3152-3153, 3373-3417); the confirm here is the commit, which carries the record.
std::optional<coop::net::Served> GrantPut(uint8_t slot, const caw::Request& q) {
    cas::Hold h;
    h.kind = cas::HoldKind::Reservation;
    h.slot = slot;
    h.id = q.id;
    h.eid = q.eid;
    h.record = q.record;
    h.grantedMs = coop::net::NowMs();
    if (g_noReservation) return std::nullopt;   // the red: the grant stands with no hold (container_act_no_reservation)
    if (cas::Live().Open(std::move(h))) return std::nullopt;
    Bump(Tally::GrantUnsent);   // cannot happen past holdsWait
    Answer(slot, ReplyOf(internal::Verdict::Gone, q.id));
    return coop::net::Served::Done;
}

void ResetPutDev() {
    g_noReservation = g_noLapse = g_countJudged = false;
    g_decisionObserver = nullptr;
    for (dev::PutJudged& j : g_judged) j = dev::PutJudged{};
    for (OrderEvent& e : g_order) e = OrderEvent{};
    g_orderSeq = 0;
}

void NoteOrder(uint8_t slot, uint32_t eid, bool grant) {
    if (!g_countJudged) return;
    ++g_orderSeq;
    g_order[g_orderSeq % kOrderRing] = OrderEvent{g_orderSeq, eid, slot, grant};
}

// A put head was judged (not the early return of a head that waits): counted for the drill when it asks.
void NoteJudged(uint8_t slot, uint16_t id) {
    if (!g_countJudged || slot >= coop::net::kMaxPeers) return;
    dev::PutJudged& j = g_judged[slot];
    const uint64_t now = coop::net::NowMs();
    if (j.id != id || !j.n) j = dev::PutJudged{id, 0, now, now};
    ++j.n;
    j.lastMs = now;
}

void NoteDecided(uint8_t slot, uint16_t id, uint32_t eid, internal::Verdict v, const internal::PutInputs& in) {
    if (g_decisionObserver) g_decisionObserver(dev::PutDecision{slot, id, eid, v, in.countAtCap, in.bytesOver});
}

void SendTruthNow(uint8_t slot, uint32_t eid) { coop::props::container_contents_sync::SendTruthToSlot(eid, slot); }

namespace {

// The guest's done put: the item has left its keeping, so it leaves the count too (coop/items/money_counts), whatever the
// insert comes to. False when its unit went another way since the grant: nothing is filed, and the host's truth goes back.
bool SpendPut(uint8_t slot, uint32_t eid, const SR::SaveRecord& record) {
    std::wstring name;
    if (!SR::RecordName(record, name) || coop::money_counts::TrySpend(slot, name, "a put into a container")) return true;
    Bump(Tally::PutDoneLost);
    SendTruthNow(slot, eid);
    return false;
}

enum class DoneCheck : uint8_t { Insert, NoRoom, Gone, NotReady };
// What a done (timely or late) finds on the live container, after its size was bounded by the asked one (MTA bounds a
// client-set value at the store, CGame.cpp:2731-2736, 2743-2753): the caps and the filter are read again, since the
// host's own writers are not stopped by a reservation. The record is the one the container stored, so its fridge flag
// is already counted. Volume overfill is accepted: the client's own fit ran the game's whole test. A container whose
// slice is not ready cannot be read: NotReady, and the insert waits on the owed path.
DoneCheck CheckPutDone(uint32_t eid, const SR::SaveRecord& committed, bool otherHolds, const char*& why) {
    why = "";
    bool countAtCap = false, bytesOver = false;
    const cre::EditResult read = ReadFit(eid, committed, /*flagBytes=*/0, countAtCap, bytesOver);
    if (read == cre::EditResult::NoElement || read == cre::EditResult::NoInventory) {
        why = "the container is gone";
        return DoneCheck::Gone;
    }
    if (read == cre::EditResult::NotReady) {
        why = "the container is not ready";
        return DoneCheck::NotReady;
    }
    void* const cls = ue_wrap::class_resolve::ResolveClass(committed.className.c_str(), ue_wrap::prop::PropFamily(),
                                                         ue_wrap::class_resolve::Load::LookupOnly).cls;
    bool filtered = false;
    const bool filterRead = cls && ci::FilterHolds(ci::InventoryOf(coop::element::LivePropActor(eid)), cls, filtered);
    if (otherHolds) why = "another hold stands on it";
    else if (countAtCap) why = "record cap";
    else if (bytesOver) why = "byte cap";
    else if (!filterRead) why = "filter unreadable";
    else if (filtered) why = "filtered";
    return *why ? DoneCheck::NoRoom : DoneCheck::Insert;
}

}  // namespace

// A timely done, re-checked on the live container and inserted where the client's container stored it, neutered as a
// record off the wire. A done the re-check refuses is lost, named, and the host's truth goes back to its sender.
void PlaceTimelyDone(cas::Hold h, const caw::Commit& c) {
    if (!SpendPut(h.slot, h.eid, c.record)) return;
    const char* why = "";
    const DoneCheck check = CheckPutDone(h.eid, c.record, /*otherHolds=*/false, why);
    if (check == DoneCheck::NotReady)
        UE_LOGI("container_act: slot=%u id=%u eid=%u put done, the container is not ready; the insert is owed",
                static_cast<unsigned>(h.slot), static_cast<unsigned>(h.id), static_cast<unsigned>(h.eid));
    if (check == DoneCheck::Gone) {
        Bump(Tally::TargetGone);
        UE_LOGI("container_act: slot=%u id=%u eid=%u put done, the container is gone and the item with it",
                static_cast<unsigned>(h.slot), static_cast<unsigned>(h.id), static_cast<unsigned>(h.eid));
        return;
    }
    if (check == DoneCheck::NoRoom) {
        Bump(Tally::PutDoneLost);
        NoteRefusal(h.slot, "put done refused at the insert");
        UE_LOGW("container_act: put done refused at the insert (eid %u, %ls, %s) -- the item is lost",
                static_cast<unsigned>(h.eid), c.record.className.c_str(), why);
        SendTruthNow(h.slot, h.eid);
        return;
    }
    h.index = c.index;
    h.record = c.record;
    const uint8_t slot = h.slot;
    const uint32_t eid = h.eid;
    Place(std::move(h), "put committed", cre::Source::Wire, "inserted");
    if (check == DoneCheck::Insert) NoteOrder(slot, eid, /*grant=*/false);   // a NotReady insert is owed, not done
}

// A commit whose hold is gone: the deadline released a reservation and left its tombstone, so an honest client's late
// answer ends here (no precedent in MTA, which ignores a confirm that finds no reservation, CGame.cpp:3376; here the
// replay already moved the item out of the client's inventory). True when the commit was a tombstone's, consumed
// whatever came of it; false when it has none, so it is a bad commit. A late done is inserted like a timely one,
// unless the container has since filled past a cap, taken a hold or filtered the class: then it is named and lost.
bool LateCommit(uint8_t slot, const caw::Commit& c) {
    if ((c.committed == 1) != c.hasRecord) return false;
    std::optional<cas::Tombstone> t = cas::Live().ConsumeTombstone(slot, c.id, c.eid);
    if (!t) return false;
    if (c.committed == 0) {
        UE_LOGI("container_act: slot=%u id=%u eid=%u late put abort, nothing to release", static_cast<unsigned>(slot),
                static_cast<unsigned>(c.id), static_cast<unsigned>(c.eid));
        return true;
    }
    std::wstring name;
    if (c.record.className != t->className || !SR::RecordName(c.record, name) || name != t->name) {
        Bump(Tally::BadCommit);
        NoteRefusal(slot, "late commit names another record");
        UE_LOGI("container_act: slot=%u id=%u eid=%u late put done names another record -> bad",
                static_cast<unsigned>(slot), static_cast<unsigned>(c.id), static_cast<unsigned>(c.eid));
        SendTruthNow(slot, c.eid);
        return true;
    }
    if (!internal::DoneSizeOk(t->askedBytes, c.record)) {
        Bump(Tally::BadCommit);
        NoteRefusal(slot, "late put done larger than asked");
        UE_LOGI("container_act: slot=%u id=%u eid=%u late put done larger than asked -> bad",
                static_cast<unsigned>(slot), static_cast<unsigned>(c.id), static_cast<unsigned>(c.eid));
        SendTruthNow(slot, c.eid);
        return true;
    }
    if (!SpendPut(slot, c.eid, c.record)) return true;
    const char* why = "";
    const DoneCheck check = CheckPutDone(c.eid, c.record, cas::Live().HoldOn(c.eid), why);
    if (check == DoneCheck::NotReady)
        UE_LOGI("container_act: slot=%u id=%u eid=%u late put done, the container is not ready; the insert is owed",
                static_cast<unsigned>(slot), static_cast<unsigned>(c.id), static_cast<unsigned>(c.eid));
    if (check == DoneCheck::Gone) {
        Bump(Tally::TargetGone);
        UE_LOGI("container_act: slot=%u id=%u eid=%u late put done, the container is gone and the item with it",
                static_cast<unsigned>(slot), static_cast<unsigned>(c.id), static_cast<unsigned>(c.eid));
        return true;
    }
    if (check == DoneCheck::NoRoom) {
        Bump(Tally::BadCommit);
        Bump(Tally::LateDoneLost);
        NoteRefusal(slot, "late put done over the cap");
        UE_LOGW("container_act: late put done over the cap (eid %u, %ls) -- the item is lost",
                static_cast<unsigned>(c.eid), c.record.className.c_str());
        SendTruthNow(slot, c.eid);
        return true;
    }
    cas::Hold h;
    h.slot = slot;
    h.id = c.id;
    h.eid = c.eid;
    h.index = c.index;
    h.record = c.record;
    Bump(Tally::LateDone);
    UE_LOGI("container_act: late put done inserted (eid %u, %ls)", static_cast<unsigned>(c.eid),
            c.record.className.c_str());
    Place(std::move(h), "late put done", cre::Source::Wire, "inserted");
    return true;
}

}  // namespace detail

namespace internal {

Verdict DecidePut(const PutInputs& in, Tally* refusal) {
    Tally none = Tally::kCount;
    Tally& why = refusal ? *refusal : none;
    why = Tally::kCount;
    const Inputs& b = in.base;
    if (!b.worldReady) return Verdict::Wait;
    if (b.holdsWait) return Verdict::Wait;
    if (b.reach == cr::Reach::NoBody) return Verdict::Wait;
    if (b.container == Container::Gone) return Verdict::Gone;
    if (b.container == Container::NotReady) return Verdict::Wait;
    if (b.reach == cr::Reach::Unreachable) return Verdict::Reach;
    if (!in.termsRead) return Verdict::Wait;
    if (in.locked) return Verdict::Locked;
    if (in.slowed) return Verdict::Lapsed;
    if (!in.nameOk) { why = Tally::PutNoName; return Verdict::Refused; }
    if (!in.classResolved) { why = Tally::PutClassUnresolved; return Verdict::Refused; }
    if (!in.propClass) { why = Tally::PutNotProp; return Verdict::Refused; }
    if (!in.leafOk) { why = Tally::PutBadLeaf; return Verdict::Refused; }
    if (!in.filterRead) return Verdict::Wait;
    if (in.filterHolds) { why = Tally::PutFiltered; return Verdict::Refused; }
    if (in.mailboxContainer) { why = Tally::PutIntoMailbox; return Verdict::Refused; }
    if (!in.rowRead) return Verdict::Wait;
    if (in.rowRefuses) { why = Tally::PutRowRefuses; return Verdict::Refused; }
    if (!in.volumeRead) return Verdict::Wait;
    if (!in.volumeKnown) { why = Tally::PutUnknownName; return Verdict::Refused; }
    if (in.countAtCap || in.bytesOver) return Verdict::NoSpace;
    if (!in.infinite && in.currVol + in.volume > in.maxVol) return Verdict::NoSpace;
    if (in.uncounted) { why = Tally::PutUncounted; return Verdict::Refused; }
    return Verdict::Grant;
}

bool StoredMatches(const SR::SaveRecord& asked, const SR::SaveRecord& stored) {
    std::wstring askedName, storedName;
    return asked.className == stored.className && SR::RecordName(asked, askedName) &&
           SR::RecordName(stored, storedName) && askedName == storedName;
}

bool FloppyBoundOk(bool fromClient, bool discClass, const SR::SaveRecord& record, int32_t maxReadWrites) {
    return !fromClient || !discClass || ue_wrap::floppy_disc::DiscLeafOk(record, maxReadWrites, nullptr);
}

bool DoneSizeOk(size_t askedBytes, const SR::SaveRecord& committed) {
    return prw::RecordBytes(committed) <= askedBytes + caw::kPutStoredSlack;
}

const char* PutWaitCause(const PutInputs& in) {
    if (!in.base.worldReady) return "the sender's world is not ready";
    if (in.base.holdsWait) return "a hold stands in its way";
    if (in.base.reach == cr::Reach::NoBody) return "the sender's body has no pose";
    if (in.base.container == Container::NotReady) return "the container is not ready";
    if (!in.termsRead) return "the container's terms did not read";
    if (!in.filterRead) return "the container's filter did not read";
    if (!in.rowRead) return "the list_props row did not read";
    if (!in.volumeRead) return "the volume of the name did not read";
    return "the container is not ready";
}

}  // namespace internal

}  // namespace coop::props::container_act_host

namespace coop::props::container_act_host::dev {

void NoReservation(bool on) { g_noReservation = on; }
void NoLapse(bool on) { g_noLapse = on; }
void CountPutJudgements(bool on) { g_countJudged = on; }
void SetPutDecisionObserver(PutDecisionObserver fn) { g_decisionObserver = fn; }
PutJudged LastPutJudged(uint8_t slot) { return slot < coop::net::kMaxPeers ? g_judged[slot] : PutJudged{}; }

uint32_t OrderSeq(uint32_t eid, uint8_t slot, bool grant) {
    uint32_t first = 0;
    for (const OrderEvent& e : g_order)
        if (e.seq && e.eid == eid && e.slot == slot && e.grant == grant && (!first || e.seq < first)) first = e.seq;
    return first;
}

}  // namespace coop::props::container_act_host::dev
