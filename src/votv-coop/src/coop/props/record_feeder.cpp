// coop/props/record_feeder.cpp -- see coop/props/record_feeder.h.

#include "coop/props/record_feeder.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <atomic>
#include <memory>

namespace coop::props::record_feeder {

namespace B = coop::net::bulk;

namespace {

const char* LaneName(uint8_t lane) { return lane == static_cast<uint8_t>(Lane::Record) ? "record" : "contents"; }

Feeder g_feeder;
// Set from the drill's thread, read on the game thread.
std::atomic<dev::Observer> g_observer{nullptr};

void Notify(dev::Event ev, const FeedKey& k, int slot, size_t bytes, uint64_t hash) {
    if (const dev::Observer fn = g_observer.load(std::memory_order_acquire)) fn(ev, k, slot, bytes, hash);
}

// The world changed: a key names an element of the old world, and an element id can be reused in the next.
void OnWorldChange() noexcept { g_feeder.Clear(); }

// The drill's reds (never set in play): the feeder keeps no stickiness, so a small publish goes at once on Default behind a stream;
// and a body over the blob ceiling is refused, as it was before the bulk path.
bool RedFeederOff() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::record_feeder_off);
    return v;
}
bool RedBulkOff() {
    static const bool v = coop::config::ResolveFlag(coop::config_registry::rows::bulk_record_off);
    return v;
}

}  // namespace

FeedKey ContentsKey(uint32_t eid) {
    FeedKey k;
    k.lane = static_cast<uint8_t>(Lane::Contents);
    k.key = std::to_wstring(eid);
    return k;
}

bool ContentsEid(const FeedKey& k, uint32_t& eid) {
    if (k.key.empty() || k.key.size() > 10) return false;
    uint64_t v = 0;
    for (const wchar_t c : k.key) {
        if (c < L'0' || c > L'9') return false;
        v = v * 10 + static_cast<uint64_t>(c - L'0');
    }
    if (v > 0xFFFFFFFFull) return false;
    eid = static_cast<uint32_t>(v);
    return true;
}

EndClass Classify(B::SendState state, B::Reason reason) {
    if (state == B::SendState::Done) return EndClass::Done;
    switch (reason) {
    case B::Reason::Leaving:
    case B::Reason::World:
        return EndClass::PeerGone;
    case B::Reason::UnknownType:
    case B::Reason::Direction:
    case B::Reason::Bound:
    case B::Reason::Crc:
    case B::Reason::Inflate:
    case B::Reason::SinkRefused:
    case B::Reason::Malformed:
        return EndClass::Deterministic;
    case B::Reason::Busy:
    case B::Reason::PreWorld:
    case B::Reason::Abort:
    case B::Reason::Applied:
        break;
    }
    return EndClass::Transient;
}

const Feeder::PeerFeed* Feeder::Find_(int slot, Lane lane) const {
    if (!env_.connectionOf) return nullptr;
    const uint32_t conn = env_.connectionOf(slot);
    if (conn == 0) return nullptr;
    const auto it = peers_.find(PeerKey{conn, static_cast<uint8_t>(lane)});
    return it == peers_.end() ? nullptr : &it->second;
}

bool Feeder::Held(const FeedKey& key, int slot) const {
    const PeerFeed* pf = Find_(slot, static_cast<Lane>(key.lane));
    return !env_.redFeederOff && pf && (pf->dirty.count(key) != 0 || (pf->inflight && pf->inKey == key));
}

bool Feeder::Take(const FeedKey& key, int slot, size_t bodyBytes, bool fanout, const Kept* kept) {
    if (key.lane >= kLaneCount || !env_.connectionOf) return false;
    const LaneOps& ops = ops_[key.lane];
    if (!ops.smallCeiling) return false;
    const uint32_t conn = env_.connectionOf(slot);
    if (conn == 0) return false;
    const PeerKey pk{conn, key.lane};
    const auto found = peers_.find(pk);
    const bool sticky = !env_.redFeederOff && found != peers_.end() &&
                        (found->second.dirty.count(key) != 0 || (found->second.inflight && found->second.inKey == key));
    if (!sticky && bodyBytes <= ops.smallCeiling()) return false;
    PeerFeed& pf = peers_[pk];
    pf.slot = slot;
    if (pf.dirty.size() >= kMaxDirtyPerPeer && pf.dirty.count(key) == 0) {
        if (!(pf.inflight && pf.inKey == key)) return false;   // a new key past the bound is the caller's to send
        // The key streams, so its newer publish must not go small ahead of that stream; no entry can hold it yet.
        pf.hasPending = true;
        pf.pendingFanout = pf.pendingFanout || fanout;
        return true;
    }
    if (kept && kept->body) MakeRoomForKept_(pf, key, kept->body->size());
    const auto ins = pf.dirty.try_emplace(key);
    Entry& e = ins.first->second;
    if (ins.second) {
        e.order = pf.nextOrder++;
        e.crossed = pf.inflight && pf.inKey == key;
    }
    e.fanout = e.fanout || fanout;
    e.tries = 0;
    e.nextTryMs = 0;
    if (kept && kept->body) {
        e.kept = kept->body;
        e.keptHead = kept->head;
    } else {
        e.kept.reset();
    }
    return true;
}

// Before `key` takes a relayed body of `incoming` bytes: the bodies the peer's other entries keep are held to kMaxKeptBytes, the
// oldest kept key dropped first. One line per peer.
void Feeder::MakeRoomForKept_(PeerFeed& pf, const FeedKey& key, size_t incoming) {
    size_t held = incoming;
    for (const auto& kv : pf.dirty)
        if (kv.second.kept && !(kv.first == key)) held += kv.second.kept->size();
    while (held > kMaxKeptBytes) {
        auto oldest = pf.dirty.end();
        for (auto it = pf.dirty.begin(); it != pf.dirty.end(); ++it)
            if (it->second.kept && !(it->first == key) && (oldest == pf.dirty.end() || it->second.order < oldest->second.order)) oldest = it;
        if (oldest == pf.dirty.end()) return;
        held -= oldest->second.kept->size();
        if (!pf.keptWarned && !env_.quiet) {
            UE_LOGW("record_feeder: slot %d holds more than %zu B of relayed bodies -- the oldest (%s key '%ls') is dropped and that "
                    "peer's copy stays divergent until it is published again (said once per peer)",
                    pf.slot, kMaxKeptBytes, LaneName(oldest->first.lane), oldest->first.key.c_str());
        }
        pf.keptWarned = true;
        pf.dirty.erase(oldest);
    }
}

// The streaming key's newer publish, held while the dirty set was full: marked when a place is free, else dropped once the stream
// is over, said once.
void Feeder::PromotePending_(PeerFeed& pf) {
    if (!pf.hasPending) return;
    const bool present = pf.dirty.count(pf.inKey) != 0;
    if (!present && pf.dirty.size() >= kMaxDirtyPerPeer) {
        if (pf.inflight) return;   // a place may free before the stream ends
        pf.hasPending = false;
        if (pf.warned.insert(pf.inKey).second && !env_.quiet)
            UE_LOGW("record_feeder: slot %d's feeder stayed full (%zu keys) -- the newer %s for key '%ls' is dropped; that peer's copy "
                    "stays divergent until the key is published again", pf.slot, kMaxDirtyPerPeer, LaneName(pf.inKey.lane),
                    pf.inKey.key.c_str());
        return;
    }
    const auto ins = pf.dirty.try_emplace(pf.inKey);
    Entry& e = ins.first->second;
    if (ins.second) {
        e.order = pf.nextOrder++;
        e.crossed = true;   // a stream of this key has gone to the peer
    }
    e.fanout = e.fanout || pf.pendingFanout;
    e.tries = 0;
    e.nextTryMs = 0;
    pf.hasPending = false;
    pf.pendingFanout = false;
}

void Feeder::NoteEnd(uint32_t connection, Lane lane, uint32_t handle, B::SendState st, B::Reason why) {
    ends_.push_back(EndNote{connection, static_cast<uint8_t>(lane), handle, st, why});
}

void Feeder::OnPeerGone(int slot) {
    for (auto it = peers_.begin(); it != peers_.end();) {
        if (it->second.slot == slot) it = peers_.erase(it);
        else ++it;
    }
}

void Feeder::Clear() {
    peers_.clear();
    ends_.clear();
}

size_t Feeder::DirtyCount(int slot, Lane lane) const {
    const PeerFeed* pf = Find_(slot, lane);
    return pf ? pf->dirty.size() : 0;
}

bool Feeder::Streaming(int slot, Lane lane) const {
    const PeerFeed* pf = Find_(slot, lane);
    return pf && pf->inflight;
}

bool Feeder::Latched(int slot, const FeedKey& key) const {
    const PeerFeed* pf = Find_(slot, static_cast<Lane>(key.lane));
    return pf && pf->latch.count(key) != 0;
}

void Feeder::Backoff_(PeerFeed& pf, const FeedKey& k, uint64_t now, const char* why) {
    const auto it = pf.dirty.find(k);
    if (it == pf.dirty.end()) return;
    Entry& e = it->second;
    if (++e.tries > kMaxTries) {
        if (!env_.quiet) UE_LOGW("record_feeder: gave up feeding the %s for key '%ls' to slot %d after %d attempts (%s) -- that peer's copy "
                "stays divergent until the key is published again",
                LaneName(k.lane), k.key.c_str(), pf.slot, kMaxTries, why);
        pf.dirty.erase(it);
        return;
    }
    e.nextTryMs = now + (kBackoffMs << (e.tries - 1));
}

void Feeder::Latch_(PeerFeed& pf, const FeedKey& k, uint64_t hash, const char* why) {
    if (pf.latch.size() >= kMaxLatched && pf.latch.count(k) == 0) pf.latch.clear();
    pf.latch[k] = hash;
    if (pf.warned.size() >= kMaxLatched) pf.warned.clear();
    if (pf.warned.insert(k).second && !env_.quiet)
        UE_LOGW("record_feeder: the %s for key '%ls' is refused for slot %d (%s) -- not fed again until its content changes",
                LaneName(k.lane), k.key.c_str(), pf.slot, why);
}

void Feeder::DrainEnds_(uint64_t now) {
    if (ends_.empty()) return;
    std::vector<EndNote> ends;
    ends.swap(ends_);
    for (const EndNote& n : ends) {
        const auto it = peers_.find(PeerKey{n.connection, n.lane});
        if (it == peers_.end()) continue;
        PeerFeed& pf = it->second;
        if (!pf.inflight || pf.inHandle != n.handle) continue;   // a callback of an older stream or connection
        pf.inflight = false;
        const FeedKey k = pf.inKey;
        switch (Classify(n.state, n.reason)) {
        case EndClass::Done:
            if (!env_.quiet) UE_LOGI("record_feeder: slot %d %s key '%ls' done", pf.slot, LaneName(k.lane), k.key.c_str());
            if (!env_.quiet) Notify(dev::Event::Done, k, pf.slot, 0, pf.inHash);
            break;
        case EndClass::Transient: {
            const auto ins = pf.dirty.try_emplace(k);   // a newer publish that already marked the key stays as it is
            if (ins.second) {
                Entry& e = ins.first->second;
                e.order = pf.nextOrder++;
                e.crossed = true;
                e.fanout = pf.inFanout;
                e.tries = pf.inTries;
            }
            Backoff_(pf, k, now, B::ReasonName(n.reason));
            break;
        }
        case EndClass::Deterministic:
            Latch_(pf, k, pf.inHash, B::ReasonName(n.reason));
            break;
        case EndClass::PeerGone:
            peers_.erase(it);
            break;
        }
    }
}

void Feeder::Turn_(const PeerKey& pk, PeerFeed& pf, uint64_t now) {
    const Lane lane = static_cast<Lane>(pk.second);
    const LaneOps& ops = ops_[pk.second];
    if (!ops.capture || !ops.sendSmall || !ops.alive || !ops.smallCeiling) return;
    std::vector<std::pair<uint64_t, FeedKey>> due;
    for (const auto& kv : pf.dirty)
        if (kv.second.nextTryMs <= now) due.emplace_back(kv.second.order, kv.first);
    std::sort(due.begin(), due.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& d : due) {
        const FeedKey& k = d.second;
        const auto it = pf.dirty.find(k);
        if (it == pf.dirty.end()) continue;
        if (!ops.alive(k)) { pf.dirty.erase(it); continue; }   // the prop or container is gone here
        const Entry e = it->second;
        if (!e.crossed && env_.crossingClear && !env_.crossingClear(pf.slot)) continue;   // an older small publish may still queue
        std::vector<uint8_t> body;
        SendHead head;
        head.fanout = e.fanout;
        // The size class sheet H-N1 names (a key's last size kept beside its mark, so the seed does not probe it twice) is not
        // built: a big key is captured at its publish, to learn its size, and again here.
        if (e.kept) {
            body = *e.kept;
            head = e.keptHead;
            head.fanout = e.fanout;
        } else if (!ops.capture(k, body, head)) {
            Backoff_(pf, k, now, "not capturable now");
            continue;
        }
        const uint64_t h = coop::blob_chunks::Fnv64(body);
        const auto lt = pf.latch.find(k);
        if (lt != pf.latch.end()) {
            if (lt->second == h) { pf.dirty.erase(k); continue; }   // the content already refused: not fed again
            pf.latch.erase(lt);
        }
        if (body.size() > ops.smallCeiling()) {
            const size_t cap = env_.bulkCap ? env_.bulkCap(pf.slot) : 0;
            if (body.size() > cap) {
                pf.dirty.erase(k);
                Latch_(pf, k, h, "over the stream's bound");
                continue;
            }
            const uint32_t conn = pk.first;
            const uint32_t handle = env_.bulkSend(pf.slot, lane, body, [this, conn, lane](uint32_t hd, B::SendState st, B::Reason r) {
                NoteEnd(conn, lane, hd, st, r);
            });
            if (handle == 0) { Backoff_(pf, k, now, "the bulk sender took no stream"); continue; }   // the key is still dirty
            pf.inflight = true;
            pf.inHandle = handle;
            pf.inKey = k;
            pf.inHash = h;
            pf.inTries = e.tries;
            pf.inFanout = e.fanout;
            pf.dirty.erase(k);
            if (ops.sent) ops.sent(pf.slot, k, body, head, true);
            if (!env_.quiet) UE_LOGI("record_feeder: slot %d %s key '%ls' streams %zu B hash %016llx", pf.slot, LaneName(k.lane), k.key.c_str(),
                    body.size(), static_cast<unsigned long long>(h));
            if (!env_.quiet) Notify(dev::Event::Streamed, k, pf.slot, body.size(), h);
            return;
        }
        if (ops.sendSmall(pf.slot, k, body, head)) {
            pf.dirty.erase(k);
            if (ops.sent) ops.sent(pf.slot, k, body, head, false);
            return;
        }
        Backoff_(pf, k, now, "the transport refused it");
    }
}

void Feeder::Tick() {
    if (peers_.empty() && ends_.empty()) return;
    const uint64_t now = env_.nowMs ? env_.nowMs() : 0;
    DrainEnds_(now);
    for (auto it = peers_.begin(); it != peers_.end();) {
        PeerFeed& pf = it->second;
        if (!env_.connectionOf || env_.connectionOf(pf.slot) != it->first.first) { it = peers_.erase(it); continue; }   // its occupant left
        PromotePending_(pf);
        if (!pf.inflight && !pf.dirty.empty()) Turn_(it->first, pf, now);
        if (!pf.inflight && pf.dirty.empty() && pf.latch.empty()) it = peers_.erase(it);
        else ++it;
    }
}

Feeder& Get() { return g_feeder; }

namespace {

// The slots a publish reaches: the broadcast's own predicate (a connection and a world that is up), or the one slot named.
int TargetSlots(coop::net::Session* s, int toSlot, int (&out)[coop::players::kMaxPeers]) {
    if (toSlot >= 0) { out[0] = toSlot; return 1; }
    int n = 0;
    for (int i = 0; i < coop::players::kMaxPeers; ++i)
        if (s->IsSlotConnected(i) && s->IsSlotWorldReady(i)) out[n++] = i;
    return n;
}

}  // namespace

SendResult Send(coop::net::Session* s, int toSlot, const FeedKey& key, const std::vector<uint8_t>& body,
                coop::net::ReliableKind kind, uint32_t (*nextSeq)(), bool fanout, const Kept* kept) {
    SendResult r;
    if (RedBulkOff() && body.size() > g_feeder.Ceiling(static_cast<Lane>(key.lane))) {
        UE_LOGW("record_feeder: refused: bulk_record_off -- the %s for key '%ls' is %zu B, over the blob ceiling, and is not sent",
                LaneName(key.lane), key.key.c_str(), body.size());
        Notify(dev::Event::Refused, key, toSlot, body.size(), coop::blob_chunks::Fnv64(body));
        return r;   // said once per publish and not retried: the red is the old refusal
    }
    const Lane lane = static_cast<Lane>(key.lane);
    int slots[coop::players::kMaxPeers];
    const int n = TargetSlots(s, toSlot, slots);
    bool anyFeeder = body.size() > g_feeder.Ceiling(lane);
    for (int i = 0; i < n && !anyFeeder; ++i) anyFeeder = g_feeder.Held(key, slots[i]);
    if (!anyFeeder) {   // nothing is held and nothing is big: the broadcast, as it always was
        const bool ok = toSlot < 0 ? coop::blob_chunks::SendBlob(s, kind, nextSeq(), body)
                                   : coop::blob_chunks::SendBlobToSlot(s, toSlot, kind, nextSeq(), body);
        r.ok = r.smallSent = ok;
        if (!ok) r.refused[r.refusedCount++] = toSlot;
        return r;
    }
    for (int i = 0; i < n; ++i) {
        if (g_feeder.Take(key, slots[i], body.size(), fanout, kept)) { r.routed = true; continue; }
        if (coop::blob_chunks::SendBlobToSlot(s, slots[i], kind, nextSeq(), body)) { r.smallSent = true; continue; }
        r.ok = false;
        r.refused[r.refusedCount++] = slots[i];
    }
    return r;
}

bool AllHeld(coop::net::Session* s, int toSlot, const FeedKey& key, bool fanout) {
    int slots[coop::players::kMaxPeers];
    const int n = TargetSlots(s, toSlot, slots);
    if (n == 0) return false;
    for (int i = 0; i < n; ++i)
        if (!g_feeder.Held(key, slots[i])) return false;
    bool marked = true;
    for (int i = 0; i < n; ++i) marked = g_feeder.Take(key, slots[i], 0, fanout) && marked;
    return marked;   // false when a mark was refused: the caller captures and sends as for any publish
}

void Install(coop::net::Session* session) {
    // The pump re-enters this about 57 times a second: the wiring is built once per session.
    static coop::net::Session* s_wired = nullptr;
    static bool s_listening = false;
    if (!s_listening) {
        s_listening = true;
        ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    }
    if (s_wired == session) return;
    s_wired = session;
    Env env;
    env.nowMs = [] { return coop::net::NowMs(); };
    env.connectionOf = [session](int slot) { return session ? session->PeerConnectionOf(slot) : uint32_t{0}; };
    env.crossingClear = [session](int slot) { return session && session->SlotBacklogClear(slot); };
    env.bulkCap = [session](int slot) {
        (void)slot;
        return static_cast<size_t>(session && session->role() == coop::net::Role::Host ? kMaxRawBytes : kClientMaxRawBytes);
    };
    env.bulkSend = [](int slot, Lane lane, const std::vector<uint8_t>& body, EndFn onEnd) {
        B::SendOptions opts;
        opts.onEnd = [onEnd](B::Handle h, const B::SendStatus& st) { onEnd(h.value, st.state, st.reason); };
        uint8_t meta[B::kMetaBytes] = {};
        meta[0] = static_cast<uint8_t>(lane);
        return B::Send(slot, B::kTypeRecord, meta, std::make_shared<const B::Bytes>(body), opts).value;
    };
    env.redFeederOff = RedFeederOff();
    g_feeder.SetEnv(std::move(env));
}

void RegisterLane(Lane lane, const LaneOps& ops) { g_feeder.SetLane(lane, ops); }

void Tick() { g_feeder.Tick(); }
namespace dev { void SetObserver(Observer fn) { g_observer.store(fn, std::memory_order_release); } }
void OnPeerGone(int slot) { g_feeder.OnPeerGone(slot); }
void OnDisconnect() { g_feeder.Clear(); }

}  // namespace coop::props::record_feeder
