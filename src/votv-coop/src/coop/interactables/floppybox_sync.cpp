// coop/interactables/floppybox_sync.cpp -- see coop/interactables/floppybox_sync.h.

#include "coop/props/prop_record_claims.h"
#include "coop/interactables/floppybox_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/bind_wait.h"
#include "coop/element/registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_lifecycle.h"  // DestroyLocalProp (deny reap)
#include "coop/session/net_pump.h"      // HasAnnouncedWorldReady
#include "coop/text/utf8_codec.h"

#include "ue_wrap/devices/floppybox.h"
#include "ue_wrap/actors/floppy_disc.h"  // IsDiscClass (the reap target gate)
#include "ue_wrap/engine/engine.h"      // ReadMainPlayerGrabState
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace coop::floppybox_sync {
namespace {

namespace FB = ue_wrap::floppybox;
namespace R = ue_wrap::reflection;
using Clock = std::chrono::steady_clock;

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr uint64_t kSweepMs = 1000;      // 1 Hz (the rack cadence)
constexpr uint64_t kDenyTtlMs = 10000;   // reap correlation window
constexpr uint16_t kBoxKind = static_cast<uint16_t>(coop::net::ReliableKind::FloppyBoxState);

uint64_t NowMs() { return static_cast<uint64_t>(::GetTickCount64()); }

uint64_t HashStr(const std::wstring& w) {
    const std::string u = coop::text::ToUtf8Exact(w);
    return coop::blob_chunks::Fnv64(reinterpret_cast<const uint8_t*>(u.data()), u.size());
}

// ---- wire ----
// head [u8 op][u32 eid]; op 0=push{[i32 type][u16 len][utf8]}, 1=pop{[u64 hash]},
// 2=deny{[u64 hash]}, 3=canonical{[u16 n]{[i32 type][u16 len][utf8]}}
void PutU16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFF));
    b.push_back(static_cast<uint8_t>(v >> 8));
}
void PutU32(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}
void PutU64(std::vector<uint8_t>& b, uint64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFF));
}
void PutStr(std::vector<uint8_t>& b, const std::wstring& w) {
    std::string u = coop::text::ToUtf8Exact(w);
    u = coop::text::CapUtf8Bytes(std::move(u), 0xFFFF);
    PutU16(b, static_cast<uint16_t>(u.size()));
    b.insert(b.end(), u.begin(), u.end());
}

struct Reader {
    const uint8_t* p; size_t n, off = 0;
    bool ok = true;
    uint8_t U8() { if (off + 1 > n) { ok = false; return 0; } return p[off++]; }
    uint16_t U16() { if (off + 2 > n) { ok = false; return 0; } uint16_t v = static_cast<uint16_t>(p[off] | (p[off+1] << 8)); off += 2; return v; }
    uint32_t U32() { if (off + 4 > n) { ok = false; return 0; } uint32_t v = 0; std::memcpy(&v, p + off, 4); off += 4; return v; }
    uint64_t U64() { if (off + 8 > n) { ok = false; return 0; } uint64_t v = 0; std::memcpy(&v, p + off, 8); off += 8; return v; }
    std::wstring Str() {
        const uint16_t len = U16();
        if (!ok || off + len > n) { ok = false; return std::wstring(); }
        std::wstring w;
        const bool wellFormed = coop::text::FromUtf8Strict(reinterpret_cast<const char*>(p + off), len, &w);
        off += len;
        if (!wellFormed) { ok = false; return std::wstring(); }
        return w;
    }
};

std::vector<uint8_t> Head(uint8_t op, uint32_t eid) {
    std::vector<uint8_t> b;
    b.push_back(op);
    PutU32(b, eid);
    return b;
}

// ---- state ----
struct Shadow {
    FB::BoxArrays arrays;
    uint64_t digest = 0;  // FB::ReadDigest of `arrays` as last seen (pre-filter)
};
std::map<uint32_t, Shadow> g_shadow;   // eid -> last known arrays + digest
struct Taken { uint32_t eid; uint64_t hash; uint64_t when; };
Taken g_takenRing[8] = {};
int g_takenNext = 0;
coop::blob_chunks::Assembler g_asm;
uint32_t g_nextSeq = 1;
uint64_t g_nextSweep = 0;
std::set<uint32_t> g_canonRetry;  // eids whose canonical send was refused
std::set<uint32_t> g_wrongClassSaid;  // eids a canonical named that are no box here (said once)
bool g_announced = false;
uint32_t g_canonicalsApplied = 0;  // canonicals a client's ClientBlob took to a bound box

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

using coop::element::LivePropActor;  // the promoted canonical eid->live-Prop resolve

std::vector<uint8_t> PackCanonical(uint32_t eid, const FB::BoxArrays& a) {
    std::vector<uint8_t> b = Head(3, eid);
    const size_t n = a.types.size() < a.data.size() ? a.types.size() : a.data.size();
    PutU16(b, static_cast<uint16_t>(n));
    for (size_t i = 0; i < n; ++i) {
        PutU32(b, static_cast<uint32_t>(a.types[i]));
        PutStr(b, a.data[i]);
    }
    return b;
}

// Bound the canonical below the blob transport cap: drop TAIL entries and WARN. The tail is the
// box's LIFO top, so what a truncated canonical loses is the most recently added discs, not the
// oldest.
std::vector<uint8_t> PackCanonicalBounded(uint32_t eid, FB::BoxArrays a) {
    std::vector<uint8_t> b = PackCanonical(eid, a);
    int dropped = 0;
    while (b.size() > coop::blob_chunks::MaxBlobBytes() && !a.data.empty()) {
        a.data.pop_back();
        if (!a.types.empty()) a.types.pop_back();
        ++dropped;
        b = PackCanonical(eid, a);
    }
    if (dropped)
        UE_LOGW("floppybox: canonical eid=%u over the %zu B transport cap -- %d tail "
                "entr(ies) dropped (OPEN-9-class residual)", eid,
                coop::blob_chunks::MaxBlobBytes(), dropped);
    return b;
}

bool ParseCanonical(Reader& r, FB::BoxArrays& a) {
    const uint16_t n = r.U16();
    for (uint16_t i = 0; i < n && r.ok; ++i) {
        a.types.push_back(static_cast<int32_t>(r.U32()));
        a.data.push_back(r.Str());
    }
    return r.ok;
}

void PrimeShadow(uint32_t eid, void* actor, FB::BoxArrays&& a) {
    Shadow sh;
    sh.arrays = std::move(a);
    FB::ReadDigest(actor, sh.digest);  // digest of the LIVE state just read/written
    g_shadow[eid] = std::move(sh);
}

bool AnyClientReady(coop::net::Session* s) {
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot)
        if (s->IsSlotWorldReady(slot)) return true;
    return false;
}

void HostBroadcastCanonical(coop::net::Session* s, uint32_t eid, void* actor) {
    FB::BoxArrays a;
    if (!FB::ReadArrays(actor, a)) return;
    // No READY client -> prime silently: the joiner gets the connect canonical at its ready edge,
    // and sending into the load window only produces refusals.
    if (!AnyClientReady(s)) {
        PrimeShadow(eid, actor, std::move(a));
        g_canonRetry.erase(eid);
        return;
    }
    // A refused send must not prime; the sweep's retry set re-sends it.
    if (coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::FloppyBoxState,
                                    g_nextSeq++, PackCanonicalBounded(eid, a))) {
        PrimeShadow(eid, actor, std::move(a));
        g_canonRetry.erase(eid);
    } else {
        if (!g_canonRetry.count(eid))
            UE_LOGW("floppybox: canonical eid=%u send refused -- retry armed (1 Hz sweep)", eid);
        g_canonRetry.insert(eid);
    }
}

void ApplyCanonicalTo(void* actor, uint32_t eid, const FB::BoxArrays& a) {
    FB::BoxArrays cur;
    if (FB::ReadArrays(actor, cur) &&
        cur.types == a.types && cur.data == a.data) {
        PrimeShadow(eid, actor, std::move(cur));  // equal: prime only
        return;
    }
    FB::WriteArraysAndGen(actor, a);
    FB::BoxArrays copy = a;
    PrimeShadow(eid, actor, std::move(copy));
    UE_LOGI("floppybox: canonical adopted (eid=%u, %zu disc(s))", eid, a.data.size());
}

// [dev] floppybox_fill_off, the floppy fill drill's red: the host's first sight is silent too, as before.
bool FillRed() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::floppybox_fill_off);
    return s;
}

// The 1 Hz sweep: derive tail ops (client) / canonical on change (host).
void Sweep(coop::net::Session* s, uint64_t now) {
    if (now < g_nextSweep) return;
    g_nextSweep = now + kSweepMs;

    g_asm.Sweep(Clock::now(), std::chrono::seconds(10));  // 1 Hz per the blob_chunks contract

    // Retry: re-send refused canonicals (host only; erased on success).
    if (IsHost() && !g_canonRetry.empty()) {
        std::set<uint32_t> retry = g_canonRetry;
        for (uint32_t eid : retry) {
            void* actor = LivePropActor(eid);
            if (!actor || !FB::IsFloppyBoxClass(R::ClassOf(actor))) {
                g_canonRetry.erase(eid);
                continue;
            }
            HostBroadcastCanonical(s, eid, actor);
        }
    }

    const bool host = IsHost();
    const bool clientReady = host || coop::net_pump::HasAnnouncedWorldReady();
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, pairs);
    for (const auto& pr : pairs) {
        if (!pr.actor || !pr.Live()) continue;
        if (!FB::IsFloppyBoxClass(R::ClassOf(pr.actor))) continue;
        const uint32_t eid = static_cast<uint32_t>(pr.id);
        // Alloc-free digest pre-filter: full ReadArrays only when the raw-buffer digest moved vs
        // the shadow.
        uint64_t dig = 0;
        if (!FB::ReadDigest(pr.actor, dig)) continue;
        auto it = g_shadow.find(eid);
        if (it != g_shadow.end() && it->second.digest == dig) continue;
        FB::BoxArrays cur;
        if (!FB::ReadArrays(pr.actor, cur)) continue;
        if (it == g_shadow.end()) {
            // First sight. A client's is a silent prime. The host's of a box with discs in it (one taken out of the
            // inventory in a running session) is told: no joiner's canonicals held it, and the record lane leaves this class.
            const bool tell = host && s->connected() && !cur.types.empty() && !FillRed();
            PrimeShadow(eid, pr.actor, std::move(cur));
            if (tell) {
                UE_LOGI("floppybox: host first sight of a box with discs (eid=%u) -- canonical broadcast", eid);
                HostBroadcastCanonical(s, eid, pr.actor);
            }
            continue;
        }
        FB::BoxArrays& prev = it->second.arrays;
        if (prev.types == cur.types && prev.data == cur.data) {
            it->second.digest = dig;  // content identical, digest churn only
            continue;
        }
        if (!s->connected() || !clientReady) {
            PrimeShadow(eid, pr.actor, std::move(cur));
            continue;
        }
        if (host) {
            UE_LOGI("floppybox: host organic change (eid=%u) -- canonical broadcast", eid);
            HostBroadcastCanonical(s, eid, pr.actor);
            continue;
        }
        // Client: derive TAIL ops -- common prefix p; pops for prev[p..] in reverse order, pushes
        // for cur[p..] in order. LIFO grammar. The shadow advances INCREMENTALLY per ACCEPTED send,
        // so a refused op stays underived-for and re-derives next sweep: no op is silently lost and
        // no dupe is re-sent.
        size_t p = 0;
        while (p < prev.data.size() && p < cur.data.size() &&
               prev.data[p] == cur.data[p] &&
               p < prev.types.size() && p < cur.types.size() &&
               prev.types[p] == cur.types[p]) ++p;
        bool refused = false;
        for (size_t i = prev.data.size(); i > p && !refused; --i) {
            const uint64_t h = HashStr(prev.data[i - 1]);
            std::vector<uint8_t> b = Head(1, eid);
            PutU64(b, h);
            if (!coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::FloppyBoxState,
                                             g_nextSeq++, b)) {
                refused = true;
                break;
            }
            g_takenRing[g_takenNext] = {eid, h, now};
            g_takenNext = (g_takenNext + 1) % 8;
            prev.types.erase(prev.types.begin() + (i - 1));
            prev.data.erase(prev.data.begin() + (i - 1));
            UE_LOGI("floppybox: pop (eid=%u hash=%016llx) -> host", eid,
                    static_cast<unsigned long long>(h));
        }
        for (size_t i = p; i < cur.data.size() && !refused; ++i) {
            std::vector<uint8_t> b = Head(0, eid);
            const int32_t type = i < cur.types.size() ? cur.types[i] : 0;
            PutU32(b, static_cast<uint32_t>(type));
            PutStr(b, cur.data[i]);
            if (!coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::FloppyBoxState,
                                             g_nextSeq++, b)) {
                refused = true;
                break;
            }
            prev.types.push_back(type);
            prev.data.push_back(cur.data[i]);
            UE_LOGI("floppybox: push (eid=%u type=%d) -> host", eid, type);
        }
        if (!refused) {
            it->second.digest = dig;  // fully handed over: SENT state complete
        }
        // refused: shadow reflects only the accepted ops; the digest stays
        // stale so the next sweep re-derives the remainder under fresh seqs.
    }
}

// DENY reap: the popper's spawned disc goes INTO THE HAND (getFloppy -> Hold Object).
// Reap-if-alive: destroy the held disc when it is disc-class within the correlation window; skip if
// it was already consumed.
void ReapDeniedPop(uint32_t eid, uint64_t hash) {
    const uint64_t now = NowMs();
    bool windowed = false;
    for (const auto& t : g_takenRing)
        if (t.eid == eid && t.hash == hash && now - t.when < kDenyTtlMs) { windowed = true; break; }
    if (!windowed) {
        UE_LOGW("floppybox: DENY (eid=%u) outside the taken window -- nothing reaped", eid);
        return;
    }
    void* localPlayer = coop::players::Registry::Get().Local();
    ue_wrap::engine::MainPlayerGrabState gs{};
    if (localPlayer && ue_wrap::engine::ReadMainPlayerGrabState(localPlayer, gs)) {
        void* held = gs.grabbingActor ? gs.grabbingActor : gs.holdingActor;
        if (held && R::IsLive(held) &&
            ue_wrap::floppy_disc::IsDiscClass(R::ClassOf(held))) {
            coop::prop_lifecycle::DestroyLocalProp(held, /*deferred*/true);
            UE_LOGW("floppybox: pop DENIED (eid=%u) -- held disc reaped", eid);
            return;
        }
    }
    UE_LOGI("floppybox: pop DENIED (eid=%u) -- disc already consumed/released, "
            "skip (content duplication is native-legal; canonical converges the box)", eid);
}

void ReplayClientBlob(const uint8_t* bytes, size_t n, int senderSlot);

// CLIENT: a whole reassembled blob (head and payload): canonicals and denies, host-authored only. A canonical
// whose box has no actor here yet is held in bind_wait for its bind (birth skew) and runs again through here.
void ClientBlob(const uint8_t* bytes, size_t n, uint8_t senderSlot) {
    Reader r{bytes, n};
    const uint8_t op = r.U8();
    const uint32_t eid = r.U32();
    if (senderSlot != 0) {
        UE_LOGW("floppybox: op=%u from non-host slot %u -- REJECTED", op,
                static_cast<unsigned>(senderSlot));
        return;
    }
    if (op == 2) {
        const uint64_t hash = r.U64();
        if (r.ok) ReapDeniedPop(eid, hash);
        return;
    }
    if (op != 3) return;
    FB::BoxArrays a;
    if (!ParseCanonical(r, a)) {
        UE_LOGW("floppybox: malformed canonical eid=%u -- dropped", eid);
        return;
    }
    void* actor = LivePropActor(eid);
    if (!actor) {
        // Not deferred: no bind is coming for this eid, so there is nothing to wait for.
        if (!coop::element::bind_wait::Hold(eid, kBoxKind, senderSlot, &ReplayClientBlob, bytes, n,
                                            /*coalesce=*/true))
            coop::element::bind_wait::NoteNeverBound(kBoxKind, eid);
        return;
    }
    if (!FB::IsFloppyBoxClass(R::ClassOf(actor))) {
        if (g_wrongClassSaid.insert(eid).second)
            UE_LOGW("floppybox: canonical eid=%u names a prop that is no prop_floppyBox_C here -- dropped", eid);
        return;
    }
    ApplyCanonicalTo(actor, eid, a);
    ++g_canonicalsApplied;
}

void ReplayClientBlob(const uint8_t* bytes, size_t n, int senderSlot) {
    ClientBlob(bytes, n, static_cast<uint8_t>(senderSlot));
}

}  // namespace

void Install(coop::net::Session* session) {
    // This lane owns the crate's floppyTypes/floppyData stack, which is exactly what the crate's
    // own save record serializes.
    coop::prop_record_claims::DeclareClassOwnedElsewhere(L"prop_floppyBox_C");
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    const uint64_t now = NowMs();
    if (!g_announced) {
        g_announced = true;
        UE_LOGI("floppybox: installed (LIFO stack lane)");
    }
    Sweep(s, now);  // self-gated 1 Hz; the assembler TTL sweep rides inside it (perf F2)
}

void OnBoxChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(p, senderSlot, blob)) return;
    if (blob.size() < 5) return;
    Reader r{blob.data(), blob.size()};
    const uint8_t op = r.U8();
    const uint32_t eid = r.U32();
    const bool host = IsHost();

    if (host) {
        void* actor = LivePropActor(eid);
        if (!actor || !FB::IsFloppyBoxClass(R::ClassOf(actor))) {
            UE_LOGW("floppybox: op=%u for unresolved box eid=%u -- dropped", op, eid);
            return;
        }
        FB::BoxArrays a;
        if (!FB::ReadArrays(actor, a)) return;
        if (op == 0) {  // push
            const int32_t type = static_cast<int32_t>(r.U32());
            const std::wstring str = r.Str();
            if (!r.ok) return;
            // REFUSE at the game's own capacity. Pushing first and warning afterwards is not a cap
            // at all: a wire op could grow the crate's two persisted TArrays without bound, into a
            // state the native addFloppy can never produce. Refusing needs no new policy and no
            // invented number -- the bound is the game's kNativeCapacity -- and the unconditional
            // canonical below is already the ack, so the pusher's optimistic local push is undone
            // by the same broadcast that acks a successful one.
            if (a.data.size() >= FB::kNativeCapacity) {
                UE_LOGW("floppybox: push REFUSED (eid=%u, from slot %u) -- box is at the "
                        "native capacity (%zu); canonical follows and heals the sender",
                        eid, static_cast<unsigned>(senderSlot), FB::kNativeCapacity);
                HostBroadcastCanonical(s, eid, actor);
                return;
            }
            a.types.push_back(type);
            a.data.push_back(str);
            FB::WriteArraysAndGen(actor, a);
            { FB::BoxArrays copy = a; PrimeShadow(eid, actor, std::move(copy)); }
            UE_LOGI("floppybox: push applied (eid=%u type=%d, from slot %u)",
                    eid, type, static_cast<unsigned>(senderSlot));
        } else if (op == 1) {  // pop: tail-anchored content search
            const uint64_t hash = r.U64();
            if (!r.ok) return;
            int32_t at = -1;
            for (size_t i = a.data.size(); i > 0; --i)
                if (HashStr(a.data[i - 1]) == hash) { at = static_cast<int32_t>(i - 1); break; }
            if (at < 0) {
                // DENY to the popper + canonical (heals its shadow).
                std::vector<uint8_t> b = Head(2, eid);
                PutU64(b, hash);
                coop::blob_chunks::SendBlobToSlot(s, senderSlot,
                                                  coop::net::ReliableKind::FloppyBoxState,
                                                  g_nextSeq++, b);
                UE_LOGW("floppybox: pop MISS (eid=%u hash=%016llx, slot %u) -- DENY sent",
                        eid, static_cast<unsigned long long>(hash),
                        static_cast<unsigned>(senderSlot));
            } else {
                a.types.erase(a.types.begin() + at);
                a.data.erase(a.data.begin() + at);
                FB::WriteArraysAndGen(actor, a);
                { FB::BoxArrays copy = a; PrimeShadow(eid, actor, std::move(copy)); }
                UE_LOGI("floppybox: pop applied (eid=%u idx=%d, from slot %u)",
                        eid, at, static_cast<unsigned>(senderSlot));
            }
        } else {
            return;  // clients never author deny/canonical
        }
        // A canonical after EVERY op: that is the ack.
        HostBroadcastCanonical(s, eid, actor);
        return;
    }

    ClientBlob(blob.data(), blob.size(), senderSlot);
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    std::vector<coop::element::Registry::ActorIdPair> pairs;
    coop::element::Registry::Get().SnapshotActorsByType(coop::element::ElementType::Prop, pairs);
    int shipped = 0;
    for (const auto& pr : pairs) {
        if (!pr.actor || !pr.Live()) continue;
        if (!FB::IsFloppyBoxClass(R::ClassOf(pr.actor))) continue;
        FB::BoxArrays a;
        if (!FB::ReadArrays(pr.actor, a)) continue;
        const uint32_t beid = static_cast<uint32_t>(pr.id);
        if (coop::blob_chunks::SendBlobToSlot(s, peerSlot,
                                              coop::net::ReliableKind::FloppyBoxState,
                                              g_nextSeq++, PackCanonicalBounded(beid, a))) {
            ++shipped;
        } else {
            // Arm the broadcast retry (it reaches the joiner too).
            g_canonRetry.insert(beid);
            UE_LOGW("floppybox: connect canonical eid=%u -> slot %d REFUSED -- "
                    "broadcast retry armed", beid, peerSlot);
        }
    }
    if (shipped)
        UE_LOGI("floppybox: connect canonicals -> slot %d (%d box(es))", peerSlot, shipped);
}

uint32_t AppliedCanonicals() { return g_canonicalsApplied; }

bool Told(uint32_t eid) { return g_shadow.count(eid) && !g_canonRetry.count(eid); }

void OnDisconnect() {
    g_canonicalsApplied = 0;
    g_shadow.clear();
    g_wrongClassSaid.clear();
    for (auto& t : g_takenRing) t = Taken{};
    g_takenNext = 0;
    g_asm.Clear();
    g_nextSweep = 0;
    g_canonRetry.clear();
    g_announced = false;
    FB::ResetCache();
}

}  // namespace coop::floppybox_sync
