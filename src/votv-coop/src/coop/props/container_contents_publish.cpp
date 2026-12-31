// coop/props/container_contents_publish.cpp -- the host-to-peers half of the contents lane: the dirty drain, the broadcast of
// one container's slice (with the guard that skips an unchanged one), and the relay of an accepted client slice. The
// ingest half (the apply, the pens, the connect seed's walk) stays in container_contents_sync.cpp, which reaches this half
// through container_contents_internal.h. See coop/props/container_contents_sync.h.

#include "coop/props/container_contents_sync.h"
#include "coop/props/container_contents_internal.h"
#include "coop/props/container_act_host.h"
#include "coop/props/container_arming.h"
#include "coop/props/container_birth.h"
#include "coop/props/container_contents_io.h"
#include "coop/props/container_slice_wire.h"
#include "coop/props/record_feeder.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_route_census.h"  // the census counts the slices a route sends
#include "coop/element/registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace coop::props::container_contents_sync {
namespace {

namespace SR = ue_wrap::save_record;
namespace cw = coop::props::container_slice_wire;
namespace ci = ue_wrap::container_inventory;
namespace cb = coop::props::container_birth;
namespace cio = coop::props::container_contents_io;
namespace ca  = coop::props::container_arming;

using coop::element::LivePropActor;

namespace RF = coop::props::record_feeder;

uint32_t g_nextSeq = 1;
uint32_t NextSeq() { return g_nextSeq++; }
std::map<uint32_t, uint64_t> g_overBound;   // container -> the hash of its over-bound slice: said once, retried never

// Containers marked dirty by a writer watch, drained on the next sweep, keyed by element id rather
// than the component pointer: IsLive cannot detect an address recycled by a new object between the
// edge and the drain, and an eid re-resolves forward, so a destroyed container stops resolving.
std::set<uint32_t> g_dirty;

// What was last sent, per eid: the hash of the records and the flags apart. Skipping an unchanged blob is what bounds the
// orphaned-buffer cost: a steady-state re-broadcast allocates nothing. A change of the container's arming with the same
// records is sent.
std::map<uint32_t, internal::Seen> g_sent;

// Containers whose broadcast the transport refused while a world-ready peer was present, and
// first publications whose contents do not read yet; retried by the sweep.
std::set<uint32_t> g_retry;

// Dev instruments: sends refused with no world-ready peer (owed to the connect replay), and the
// re-arms of those when container_retry_red is on. Reset at session end.
uint64_t g_noReadyRefusals = 0;
uint64_t g_noReadyRetries = 0;
std::set<uint32_t> g_noReadyEids;   // the containers whose fan-out met such a refusal

bool NoReadyRetryRed() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::container_retry_red);
    return s;
}

}  // namespace

namespace internal {

namespace {

// What a container's slice is built from, apart from sending it: nothing to send (unchanged, or unreadable with nothing owed),
// a read to try again, or a slice ready.
enum class Capture : uint8_t { Ready, Nothing, Retry };
struct Captured {
    std::vector<uint8_t> blob;
    Seen   seen;              // the records' hash and the arming flags that rode the slice
    size_t records = 0;
    bool   birth = false;     // a client's thrown container's birth slice
};

Capture CaptureContainer(uint32_t eid, void* inv, bool fanout, bool force, Captured& out) {
    std::vector<SR::SaveRecord> recs;
    if (!cio::ReadRecords(inv, recs)) {
        // Nothing resolvable is not a transport failure -- unless a first publication is owed for this
        // eid, which a slot not readable yet would otherwise lose for good.
        switch (cb::FirstOwed(eid, NowMs())) {
            case cb::Owed::None:    return Capture::Nothing;
            case cb::Owed::Pending: return Capture::Retry;
            case cb::Owed::GivenUp: break;
        }
        UE_LOGW("container_contents: eid=%u -- its contents never became readable; the first "
                "publication is given up", eid);
        return Capture::Nothing;
    }
    // A client ships a slice only for a container it threw: its birth.
    out.birth = !IsHostRole() && fanout && cb::IsBirthSlice(eid);
    // The host's reading of the container's arming rides every slice it sends; a client's slice carries none (container_arming).
    void* const owner = ci::OwnerOf(inv);
    if (IsHostRole()) ca::Track(eid);
    out.seen.flags = IsHostRole() ? ca::ReadFlags(owner) : uint8_t{0};
    out.seen.records = cw::RecordsHash(eid, recs);
    out.records = recs.size();
    if (!force && !out.birth) {
        const auto it = g_sent.find(eid);
        if (it != g_sent.end() && it->second.records == out.seen.records && it->second.flags == out.seen.flags)
            return Capture::Nothing;  // unchanged -- say nothing
    }
    out.blob = cw::Pack(eid, recs, out.seen.flags);
    return Capture::Ready;
}

// What a send of the slice leaves behind. The author of a mutation re-derives its own volume, mass and names here: the host
// excludes the author from the relay, and the native take path does not call updateVolumesAndMass, so the mutator's own
// displayed volume went stale while every other peer converged. A targeted send -- a joiner's seed, the truth re-sent to a
// refused author -- changed nothing on this peer, so it re-derives nothing; the seed sends every container in the world in one frame.
void NoteShipped(uint32_t eid, void* inv, bool fanout, bool baseline, const Seen& seen, size_t records, size_t bytes, bool birth) {
    if (fanout) cb::FirstSent(eid);
    if (fanout && baseline) g_sent[eid] = seen;  // only a FAN-OUT establishes what every peer has
    if (fanout && !IsHostRole()) coop::dev::container_route_census::NoteSliceSent(eid);   // dev: the route census
    if (fanout) ci::RederiveShownState(ci::OwnerOf(inv), inv);
    UE_LOGI("container_contents: eid=%u shipped %zu records (%zu B)%s%s%s",
            eid, records, bytes,
            fanout ? "" : " [targeted]",
            IsHostRole() ? "" : " [client-authored]",
            birth ? " [birth]" : "");
}

}  // namespace

// Broadcast one container.

// False if the send was refused while a world-ready peer was present, or a first publication is
// not readable yet (the caller arms the retry). Run by both peers: on the host toSlot
// < 0 fans out; on a client the same call reaches the host alone, the author-to-arbiter edge.

bool BroadcastContainer(coop::net::Session* s, uint32_t eid, void* inv, int toSlot, bool force) {
    // Every slot it would reach already holds the container in its feeder: marked again, captured at its turn, not read twice.
    if (s && RF::AllHeld(s, toSlot, RF::ContentsKey(eid), toSlot < 0)) return true;
    Captured c;
    switch (CaptureContainer(eid, inv, toSlot < 0, force, c)) {
        case Capture::Nothing: return true;
        case Capture::Retry:   return false;
        case Capture::Ready:   break;
    }
    const std::vector<uint8_t>& blob = c.blob;
    // Past the blob ceiling the slice is a stream, bounded by direction (a client's to the host is the smaller). Over that it
    // is not sent, and the caller is told it was not shipped. The refusal is deterministic, so the same slice is refused once:
    // said, and its hash kept, so a sweep that meets it again neither re-sends nor retries it. New contents try again.
    const size_t cap = IsHostRole() ? RF::kMaxRawBytes : RF::kClientMaxRawBytes;
    if (blob.size() > cap) {
        const uint64_t h = coop::blob_chunks::Fnv64(blob);
        const auto ob = g_overBound.find(eid);
        if (ob != g_overBound.end() && ob->second == h) return true;   // this slice was refused and said: nothing to retry
        if (ob == g_overBound.end())
            UE_LOGW("container_contents: eid=%u blob %zu B is over the %zu B a stream may carry -- not sent (said once per "
                    "container); its contents stay diverged", eid, blob.size(), cap);
        g_overBound[eid] = h;
        return false;
    }
    if (toSlot < 0 && s && !s->AnyWorldReadyPeer()) {
        // The fan-out skips a slot that is not world-ready, so with no world-ready peer nobody
        // could take it, and it is not attempted: a send would only be refused and warn that it
        // retries. That slot's ready edge runs the connect replay, which reads the contents then
        // (QueueConnectBroadcastForSlot); a re-arm owes nothing. A refusal with a world-ready peer
        // present still retries. Same rule as interactable_channel's SendEdge. Safe before the
        // send: slot readiness is marked on the game thread (world_ready_answer's
        // MarkSlotWorldReady), the thread of this sweep, so the check cannot race a ready edge.
        // Nobody received this hash, so no baseline of what every peer has may stand: a later edit
        // back to the old contents must be sent, not judged unchanged.
        g_sent.erase(eid);
        ++g_noReadyRefusals;
        g_noReadyEids.insert(eid);
        if (!NoReadyRetryRed()) return true;
        ++g_noReadyRetries;
        return false;
    }
    // A slot whose feeder holds the container, or a slice past the blob ceiling, goes through the feeder; the rest as ever.
    const RF::SendResult r = RF::Send(s, toSlot, RF::ContentsKey(eid), blob, coop::net::ReliableKind::ContainerContents,
                                      &NextSeq, toSlot < 0);
    // The baseline of what every peer has is claimed only when no slot went to a feeder: a feeder's turn serves one slot and never
    // claims it. A fan-out that routed a slot leaves no baseline, so the next change is published again, not judged unchanged.
    if (r.routed && toSlot < 0) g_sent.erase(eid);
    if (r.smallSent || (r.ok && !r.routed)) NoteShipped(eid, inv, toSlot < 0, !r.routed, c.seen, c.records, c.blob.size(), c.birth);
    return r.ok;
}

namespace {

coop::net::Session* g_laneSession = nullptr;

// The feeder's capture of one container's slice, from live state and with no sending. False while it cannot be built now.
bool LaneCapture(const RF::FeedKey& k, std::vector<uint8_t>& body, RF::SendHead& head) {
    uint32_t eid = 0;
    if (!RF::ContentsEid(k, eid)) return false;
    void* const actor = LivePropActor(eid);
    void* const inv = LiveWorldInventory(eid);
    if (!actor || !inv) return false;
    // A transfer in progress is published with the one that completes it.
    if (IsHostRole() && cb::Awaited(actor, 0)) return false;
    Captured c;
    if (CaptureContainer(eid, inv, head.fanout, /*force=*/true, c) != Capture::Ready) return false;
    body = std::move(c.blob);
    head.kind = coop::net::ReliableKind::ContainerContents;
    head.hash = c.seen.records;
    head.flags = c.seen.flags;
    head.birth = c.birth;
    head.records = static_cast<uint32_t>(c.records);
    return true;
}

bool LaneSendSmall(int slot, const RF::FeedKey&, const std::vector<uint8_t>& body, const RF::SendHead&) {
    return g_laneSession && coop::blob_chunks::SendBlobToSlot(g_laneSession, slot, coop::net::ReliableKind::ContainerContents,
                                                              g_nextSeq++, body);
}

void LaneSent(int, const RF::FeedKey& k, const std::vector<uint8_t>& body, const RF::SendHead& head, bool) {
    uint32_t eid = 0;
    void* const inv = RF::ContentsEid(k, eid) ? LiveWorldInventory(eid) : nullptr;
    // A feeder's turn serves one slot: it claims no baseline of what every peer has (BroadcastContainer clears it when it routes).
    if (inv) NoteShipped(eid, inv, head.fanout, /*baseline=*/false, Seen{head.hash, head.flags}, head.records, body.size(), head.birth);
}

bool LaneAlive(const RF::FeedKey& k) {
    uint32_t eid = 0;
    return RF::ContentsEid(k, eid) && LivePropActor(eid) != nullptr;
}

size_t LaneCeiling() { return coop::blob_chunks::MaxBlobBytes(); }

}  // namespace

void RegisterFeederLane(coop::net::Session* s) {
    g_laneSession = s;
    RF::LaneOps ops;
    ops.capture = &LaneCapture;
    ops.sendSmall = &LaneSendSmall;
    ops.sent = &LaneSent;
    ops.alive = &LaneAlive;
    ops.smallCeiling = &LaneCeiling;
    RF::RegisterLane(RF::Lane::Contents, ops);
}

// Host: an accepted client-authored slice on to every other peer, never back to the author:
// echoing a peer's own state reverts a newer local value and primes the baseline over it,
// silently eating that player's next action.
void RelayToOthers(coop::net::Session* s, uint8_t authorSlot, uint32_t eid, const std::vector<uint8_t>& blob) {
    if (!s || !IsHostRole()) return;
    size_t sent = 0;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (slot == static_cast<int>(authorSlot)) continue;   // NEVER back to the author
        if (!s->IsSlotConnected(slot)) continue;
        // A slice past the blob ceiling, or for a container the slot's feeder holds, is sent from the container as it is at the
        // feeder's turn: the host applied the author's slice, so its live contents are what this relay carries.
        if (RF::Get().Take(RF::ContentsKey(eid), slot, blob.size(), /*fanout=*/false)) {
            ++sent;
            continue;
        }
        if (coop::blob_chunks::SendBlobToSlot(s, slot, coop::net::ReliableKind::ContainerContents,
                                              g_nextSeq++, blob)) {
            ++sent;
        }
    }
    if (sent) {
        UE_LOGI("container_contents: relayed slot-%u authored slice to %zu other peer(s)",
                static_cast<unsigned>(authorSlot), sent);
    }
}

// The dirty drain.

void DrainDirty(coop::net::Session* s) {
    // Transport-refusal retries fold into the same set: a refused send re-enters the next sweep
    // rather than re-running the read twice in one tick.
    if (!g_retry.empty()) {
        g_dirty.insert(g_retry.begin(), g_retry.end());
        g_retry.clear();
    }
    if (g_dirty.empty()) return;

    std::set<uint32_t> dirty;
    dirty.swap(g_dirty);

    for (uint32_t eid : dirty) {
        // Resolved forward from the eid every sweep: a container destroyed since the edge stops
        // resolving.
        void* actor = LivePropActor(eid);
        if (!actor) {   // gone: nothing is owed for it any more
            cb::Forget(eid);
            ca::Untrack(eid);
            continue;
        }
        if (!ci::IsContainer(actor)) continue;
        void* inv = ci::InventoryOf(actor);
        if (!inv || !ci::IsWorldInventory(inv)) {   // BOUNDARY 1 (fail-closed)
            // A first publication owed for it waits for the component instead of ending here, and
            // is given up, said, at its deadline.
            const cb::Owed owed = cb::FirstOwed(eid, NowMs());
            if (owed == cb::Owed::None) continue;
            if (owed == cb::Owed::Pending) { g_retry.insert(eid); continue; }
            UE_LOGW("container_contents: eid=%u -- its inventory never resolved; the first publication "
                    "is given up", eid);
            continue;
        }
        // A transfer in progress is not published: what the host added to it so far merges into the
        // author's slice when it lands, and is published with it.
        if (IsHostRole() && cb::Awaited(actor, 0)) { g_retry.insert(eid); continue; }
        if (!BroadcastContainer(s, eid, inv, -1, /*force=*/false)) g_retry.insert(eid);
    }
}

// Any change of a container's records or arming reaches here: the host's overlap-put judge forgets what it refused for it.
void MarkDirty(uint32_t eid) {
    g_dirty.insert(eid);
    container_act_host::overlap::OnContainerChanged(eid);
}

std::set<uint32_t>& Dirty() { return g_dirty; }

void NoteSent(uint32_t eid, const Seen& seen) { g_sent[eid] = seen; }

void ForgetSent(uint32_t eid) { g_sent.erase(eid); }

void ResetPublish() {
    g_dirty.clear();
    g_retry.clear();
    g_noReadyRefusals = 0;
    g_noReadyRetries = 0;
    g_noReadyEids.clear();
    g_overBound.clear();
    g_sent.clear();
}

}  // namespace internal

uint64_t NoReadyRefusals() { return g_noReadyRefusals; }
uint64_t NoReadyRetries() { return g_noReadyRetries; }
bool NoReadyRefusedEid(uint32_t eid) { return g_noReadyEids.count(eid) != 0; }
bool SentBaselineKnown(uint32_t eid) { return g_sent.count(eid) != 0; }

bool SentBaselineCurrent(uint32_t eid, void* container) {
    const auto it = g_sent.find(eid);
    void* const inv = it != g_sent.end() && container ? ci::InventoryOf(container) : nullptr;
    std::vector<SR::SaveRecord> recs;
    return inv && cio::ReadRecords(inv, recs) && cw::RecordsHash(eid, recs) == it->second.records;
}
namespace {
uint32_t g_devOwed = 0;   // the container dev::HoldOwed holds, 0 for none
}  // namespace

namespace dev {

void HoldOwed(uint32_t eid, bool on) { g_devOwed = on ? eid : 0; }

}  // namespace dev

bool OwedToSlot(uint32_t eid, int slot) {
    if (eid != 0 && eid == g_devOwed) return true;
    // A box another guest threw: its thrower alone has the contents, until they land here and are relayed.
    void* const actor = LivePropActor(eid);
    if (actor && cb::Awaited(actor, 0) && !cb::Awaited(actor, static_cast<uint8_t>(slot))) return true;
    return g_dirty.count(eid) != 0 || g_retry.count(eid) != 0 || cb::HostBirthOwed(eid) ||
           RF::Get().Held(RF::ContentsKey(eid), slot);
}

}  // namespace coop::props::container_contents_sync
