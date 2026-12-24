// coop/interactables/floppy_slot_sync.cpp -- see coop/interactables/floppy_slot_sync.h.

#include "coop/interactables/floppy_slot_sync.h"

#include "floppy_slot_internal.h"

#include "coop/interactables/laptop_buffer_sync.h"  // the quad's shadow primes after a laptop apply
#include "coop/interactables/server_farm.h"         // the server boxes and their ids
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/props/disc_record_ceiling.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/devices/floppy_slot.h"
#include "ue_wrap/devices/laptop.h"

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace coop::floppy_slot_sync {
namespace {

namespace FS = ue_wrap::floppy_slot;
namespace FM = coop::server_farm;
namespace R  = ue_wrap::reflection;
namespace GT = ue_wrap::game_thread;
using namespace detail;   // the wire format (floppy_slot_wire.h): Slot, Reader, PackSlot, ParseSlot, the ops

std::atomic<coop::net::Session*> g_session{nullptr};

constexpr uint64_t kSweepMs = 1000;   // the server lane's own cadence
// The devices one canonical may name: well past any farm, and small enough that the id-twice test stays cheap.
constexpr uint16_t kMaxCanonicalDevices = 256;

// One slot entry's ceiling is disc_record::MaxBodyBytes(), the record lane's too: what one blob carries, less the
// set's own head. A disc takes 32 writes (31 on a laptop), and an sv.request row costs 1.6 KB here (a dish's
// 706-character code, in the rows and again in the save JSON), so a full disc is about 50 KB; a 32 KB ceiling
// stopped the slot crossing at 21 servers' rows. An entry past it is a claim we refuse and a canonical we
// cannot send, both loudly -- truncating instead would hand the game a JSON its own stringToSaveData cannot
// parse, which is worse than not sending.

// A client's claim is unbounded input. The window is generous next to the 1 Hz poll that
// produces one, so a peer playing normally never reaches it.
constexpr uint64_t kRateWindowMs = 2000;
constexpr int      kMaxClaimsPerWindow = 12;

uint64_t NowMs() { return static_cast<uint64_t>(::GetTickCount64()); }

// ---- devices ----

// The live devices of a kind: the farm's server boxes under their ids, or the one laptop.
constexpr FS::DeviceKind kKinds[] = {FS::DeviceKind::ServerBox, FS::DeviceKind::Laptop};

struct Device {
    DeviceKey key;
    void*     device;
};

void ReadDevices(FS::DeviceKind kind, std::vector<Device>& out) {
    out.clear();
    if (kind == FS::DeviceKind::Laptop) {
        void* laptop = ue_wrap::laptop::EnsureResolved() ? ue_wrap::laptop::Instance() : nullptr;
        if (laptop) out.push_back({{kind, kLaptopId}, laptop});
        return;
    }
    static std::vector<FM::Box> farm;  // game thread; reused, so the sweep allocates no list per second
    FM::Read(farm);
    for (const FM::Box& b : farm) out.push_back({{kind, b.id}, b.box});
}

// The live device of a key among its kind's, or null.
void* DeviceOf(const std::vector<Device>& devices, DeviceKey key) {
    for (const Device& d : devices)
        if (d.key == key) return d.device && R::IsLive(d.device) ? d.device : nullptr;
    return nullptr;
}

// ---- state ----

// The shadow tables and the laptop's generation are floppy_slot_apply.cpp's.
std::set<DeviceKey> g_retry;            // sends the transport refused
std::set<DeviceKey> g_unsendable;       // slots this peer cannot put on the wire at all
std::set<DeviceKey> g_refusedOversize;  // slots whose over-ceiling claim was already logged, one line each

// CLIENT: until the host's canonical has landed, this peer's slots are its own save's, not the
// session's. Its boxes come up at class defaults, the save's loadData fills them a tick or two
// later, and a sweep that read THAT as a local edge would claim the joiner's stale world over the
// host's live one -- publishing, as canonical, the disappearance of a disc the host inserted after
// its last save. Prime and stay mute until the host has spoken -- per kind, because each kind's
// connect set is its own blob and a refused one is retried alone: the boxes' set landing first says
// nothing about the laptop.
bool g_haveCanonical[FS::kDeviceKindCount] = {};

// CLIENT: a claim the host drops -- for its rate, its size, an unknown id or a malformed body --
// gets no answer of any kind, and this peer primed its shadow when the claim was SENT. Without
// this the divergence is permanent. Re-claim on a deadline, a bounded number of times.
struct Awaiting { uint64_t deadline = 0; int tries = 0; };
std::map<DeviceKey, Awaiting> g_awaiting;
constexpr uint64_t kAnswerMs = 4000;
constexpr int      kMaxClaimTries = 3;

// HOST: a joiner whose connect set the transport refused has a permanently stale world -- the 1 Hz
// sweep covers edges, not a set nobody asked for. Re-send it.
std::map<int, int> g_connectRetry;   // peer slot -> tries left

uint32_t GenOf(FS::DeviceKind kind) { return kind == FS::DeviceKind::Laptop ? LaptopGen() : 0; }

// HOST: the occupancy the current generation names. The generation moves when the laptop's occupancy does, however the
// host comes to see it -- its sweep, its silent prime, its answer to a claim -- and at nothing else: a claim for the disc
// the laptop already holds, or a publish the transport refused and the sweep sends again, names the same disc.
uint64_t g_laptopGenDigest = 0;
bool     g_laptopGenKnown = false;

void NoteLaptopOccupancy(void* laptop) {
    uint64_t d = 0;
    if (!FS::ReadDigest(FS::DeviceKind::Laptop, laptop, d, FS::DigestScope::Occupancy)) return;
    if (g_laptopGenKnown && d == g_laptopGenDigest) return;
    if (g_laptopGenKnown) SetLaptopGen(LaptopGen() + 1);
    g_laptopGenDigest = d;
    g_laptopGenKnown = true;
}
constexpr int kMaxConnectTries = 5;
uint64_t g_nextSweep = 0;
uint64_t g_sweeps = 0;   // [dev] the sweeps run, for a drill that waits for one
coop::blob_chunks::Assembler g_asm;
uint32_t g_nextSeq = 1;

struct Rate { uint64_t windowStart = 0; int count = 0; bool warned = false; };
std::map<uint8_t, Rate> g_rate;      // per sender slot

bool IsHost() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

bool AnyClientReady(coop::net::Session* s) {
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot)
        if (s->IsSlotWorldReady(slot)) return true;
    return false;
}

// A slot this peer cannot put on the wire -- past the size ceiling, or with rows the reader will
// not read. Prime the shadow so the sweep stops, drop the retry, and warn ONCE for this device.
// Leaving the shadow stale instead is a permanent 1 Hz re-read of the very field that is too big
// to read, with a log line every second; the slot is retried when it next changes, which is the
// only event that could make it sendable.
void ParkUnsendable(DeviceKey key, void* device, const char* why, size_t bytes) {
    if (g_unsendable.insert(key).second)
        UE_LOGW("floppy_slot_sync: device %08x's slot cannot travel (%s, %zu B) -- this peer keeps "
                "its own copy and the divergence is real; retried when the slot next changes",
                key.id, why, bytes);
    PrimeShadow(key, device);
    g_retry.erase(key);
}

// A slot that packs within the ceiling, or nothing.
bool PackOne(uint32_t id, const Slot& cur, std::vector<uint8_t>& out) {
    out.clear();
    PutU32(out, id);
    PackSlot(out, cur);
    return out.size() <= coop::disc_record::MaxBodyBytes();
}

// Pack a set of devices into canonical blobs, split at the slot cap so one huge slot cannot take
// the whole set down with it. Returns the blobs to send, in order.
std::vector<std::vector<uint8_t>> PackCanonicalSet(
    FS::DeviceKind kind, const std::vector<std::pair<uint32_t, Slot>>& entries,
    std::vector<uint32_t>* droppedOut = nullptr) {
    std::vector<std::vector<uint8_t>> blobs;
    size_t i = 0;
    while (i < entries.size()) {
        std::vector<uint8_t> body;
        uint16_t count = 0;
        while (i < entries.size()) {
            std::vector<uint8_t> one;
            PutU32(one, entries[i].first);
            PackSlot(one, entries[i].second);
            if (one.size() > coop::disc_record::MaxBodyBytes()) {
                if (droppedOut) droppedOut->push_back(entries[i].first);
                ++i;
                continue;
            }
            // Keep a whole entry together, and the blob within what one blob carries once its head is on.
            if (count > 0 && body.size() + one.size() + coop::disc_record::kSlotSetHeadBytes >
                                 coop::blob_chunks::MaxBlobBytes())
                break;
            body.insert(body.end(), one.begin(), one.end());
            ++count;
            ++i;
        }
        if (count == 0) continue;
        std::vector<uint8_t> blob;
        blob.push_back(kOpCanonical);
        blob.push_back(static_cast<uint8_t>(kind));
        PutU32(blob, GenOf(kind));
        PutU16(blob, count);
        blob.insert(blob.end(), body.begin(), body.end());
        blobs.push_back(std::move(blob));
    }
    return blobs;
}

// Every change of the laptop's occupancy this lane takes -- a claim sent, a publish, a canonical written -- moves the
// disc's rows with it, so the quad's shadow takes them there: an edit made after it is the quad's to send, and one made
// before it rode the slot. The apply (floppy_slot_apply.cpp) reaches this through its occupancy hook.
void PrimeQuadForLaptop() { coop::laptop_buffer_sync::PrimeQuadBaseline(); }

void PrimeQuadIfLaptop(FS::DeviceKind kind) {
    if (kind == FS::DeviceKind::Laptop) PrimeQuadForLaptop();
}

// ---- host ----

void HostBroadcastOne(coop::net::Session* s, DeviceKey key, void* device) {
    const FS::DeviceKind kind = key.kind;
    if (kind == FS::DeviceKind::Laptop) NoteLaptopOccupancy(device);
    Slot cur;
    if (!ReadSlotOf(kind, device, cur)) {
        ParkUnsendable(key, device, "its rows did not read", 0);
        return;
    }
    // No READY client -> prime silently. Publishing into the host's own world load only produces
    // refused chunks, and the joiner's ready edge sends the whole set anyway.
    if (!AnyClientReady(s)) {
        PrimeShadow(key, device);
        PrimeQuadIfLaptop(kind);
        g_retry.erase(key);
        return;
    }
    std::vector<uint8_t> body;
    if (!PackOne(key.id, cur, body)) {
        ParkUnsendable(key, device, "past the size ceiling", body.size());
        return;
    }
    std::vector<uint8_t> blob;
    blob.push_back(kOpCanonical);
    blob.push_back(static_cast<uint8_t>(kind));
    PutU32(blob, GenOf(kind));
    PutU16(blob, 1);
    blob.insert(blob.end(), body.begin(), body.end());
    if (coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::FloppySlotState, g_nextSeq++,
                                    blob)) {
        PrimeShadow(key, device);
        PrimeQuadIfLaptop(kind);
        g_retry.erase(key);
        g_unsendable.erase(key);
    } else {
        if (!g_retry.count(key))
            UE_LOGW("floppy_slot_sync: canonical for device %08x send refused -- retry armed "
                    "(1 Hz sweep)", key.id);
        g_retry.insert(key);
    }
}

// ---- client ----

void ClientClaim(coop::net::Session* s, DeviceKey key, void* device) {
    const FS::DeviceKind kind = key.kind;
    Slot cur;
    if (!ReadSlotOf(kind, device, cur)) {
        ParkUnsendable(key, device, "its rows did not read", 0);
        return;
    }
    eject_back::NoteClaim(key, cur);
    std::vector<uint8_t> body;
    if (!PackOne(key.id, cur, body)) {
        ParkUnsendable(key, device, "past the size ceiling", body.size());
        return;
    }
    std::vector<uint8_t> blob;
    blob.push_back(kOpClaim);
    blob.push_back(static_cast<uint8_t>(kind));
    blob.insert(blob.end(), body.begin(), body.end());
    if (coop::blob_chunks::SendBlob(s, coop::net::ReliableKind::FloppySlotState, g_nextSeq++,
                                    blob)) {
        // The claim is a report, not the truth: prime on the SENT state so the poll stops
        // re-claiming, and let the host's canonical correct it if the host said otherwise.
        PrimeShadow(key, device);
        NoteShadowDisc(key, cur);
        PrimeQuadIfLaptop(kind);
        g_retry.erase(key);
        g_unsendable.erase(key);
        auto& aw = g_awaiting[key];
        if (aw.deadline == 0) aw.tries = 0;
        aw.deadline = NowMs() + kAnswerMs;
        UE_LOGI("floppy_slot_sync: CLIENT claim sent (device=%08x type=%d rw=%d rows=%zu json=%zu entry=%zu B "
                "key '%ls')", key.id, cur.st.floppyType, cur.st.readWrites, cur.c.data.size(),
                cur.c.objectData.size(), body.size(), FS::ObjectDataKey(cur.c.objectData).c_str());
    } else {
        if (!g_retry.count(key))
            UE_LOGW("floppy_slot_sync: claim for device %08x send refused -- retry armed", key.id);
        g_retry.insert(key);
    }
}

// Every device's slot to one joiner. True when every blob was accepted; a refused one leaves the
// retry armed, because the 1 Hz sweep covers EDGES and a set nobody asked for is not an edge.
bool SendConnectSetOf(coop::net::Session* s, int peerSlot, FS::DeviceKind kind) {
    if (!FS::EnsureResolved(kind)) return false;
    std::vector<Device> devices;
    ReadDevices(kind, devices);
    std::vector<std::pair<uint32_t, Slot>> entries;
    for (const Device& d : devices) {
        if (!d.device || !R::IsLive(d.device)) continue;
        Slot cur;
        if (!ReadSlotOf(kind, d.device, cur)) continue;
        // No prime here: the shadow tracks what the host last BROADCAST, and this set goes to one
        // joiner. Priming it would swallow a change the already-connected peers have not had yet.
        entries.emplace_back(d.key.id, std::move(cur));
    }
    // Nothing to send is not the same as nothing to do: before the host's own world is up
    // ReadDevices answers zero, and treating that as a delivered set would leave the joiner
    // muted for the session -- it stays silent until a canonical lands.
    if (entries.empty()) return false;
    std::vector<uint32_t> dropped;
    auto blobs = PackCanonicalSet(kind, entries, &dropped);
    for (uint32_t id : dropped)
        if (void* const d = DeviceOf(devices, {kind, id}))
            ParkUnsendable({kind, id}, d, "past the size ceiling in the connect set", 0);
    int sent = 0;
    for (auto& b : blobs)
        if (coop::blob_chunks::SendBlobToSlot(s, peerSlot, coop::net::ReliableKind::FloppySlotState,
                                              g_nextSeq++, b))
            ++sent;
    const bool whole = sent == static_cast<int>(blobs.size());
    UE_LOGI("floppy_slot_sync: connect set -> slot %d (kind %u: %zu device(s) in %d of %zu blob(s), generation %u)",
            peerSlot, static_cast<unsigned>(kind), entries.size(), sent, blobs.size(), GenOf(kind));
    // The laptop's file quad follows its slot on the same lane and under the same generation, so a joiner takes the
    // disc before its files, and a set the transport refused brings its quad with its retry.
    if (whole && kind == FS::DeviceKind::Laptop) coop::laptop_buffer_sync::QueueConnectBroadcastForSlot(peerSlot);
    return whole;
}

// The boxes', then the laptop's: a kind that did not go out keeps the retry armed.
bool SendConnectSet(coop::net::Session* s, int peerSlot) {
    bool whole = true;
    for (FS::DeviceKind kind : kKinds) whole = SendConnectSetOf(s, peerSlot, kind) && whole;
    if (whole) g_connectRetry.erase(peerSlot);
    return whole;
}

// A joiner whose set the transport refused would otherwise keep a world it has never been told
// about: it primes its own slots and stays mute until one of them changes, which may be never.
void DrainConnectRetries(coop::net::Session* s) {
    if (g_connectRetry.empty()) return;
    std::vector<int> slots;
    for (const auto& kv : g_connectRetry) slots.push_back(kv.first);
    for (int slot : slots) {
        auto it = g_connectRetry.find(slot);
        if (it == g_connectRetry.end()) continue;
        if (!s->IsSlotWorldReady(slot)) { g_connectRetry.erase(it); continue; }
        if (--it->second <= 0) {
            UE_LOGW("floppy_slot_sync: connect set to slot %d refused %d times -- giving up; that "
                    "peer's device slots stay stale until one of them changes", slot,
                    kMaxConnectTries);
            g_connectRetry.erase(it);
            continue;
        }
        SendConnectSet(s, slot);
    }
}

// CLIENT: has the host answered the claim we sent for this slot? An answer is a canonical, and
// the host drops a claim silently for four different reasons, so a claim with no answer is
// re-sent a bounded number of times and then parked -- never left as a permanent divergence.
bool AnswerOverdue(DeviceKey key, void* device) {
    auto it = g_awaiting.find(key);
    if (it == g_awaiting.end()) return false;
    if (NowMs() < it->second.deadline) return false;
    if (it->second.tries >= kMaxClaimTries) {
        g_awaiting.erase(it);
        ParkUnsendable(key, device, "the host never answered the claim", 0);
        return false;
    }
    ++it->second.tries;
    it->second.deadline = NowMs() + kAnswerMs;
    return true;
}

bool RateAllows(uint8_t senderSlot, bool& warnNow) {
    const uint64_t now = NowMs();
    Rate& r = g_rate[senderSlot];
    if (now - r.windowStart >= kRateWindowMs) { r.windowStart = now; r.count = 0; r.warned = false; }
    if (r.count >= kMaxClaimsPerWindow) {
        warnNow = !r.warned;
        r.warned = true;
        return false;
    }
    ++r.count;
    return true;
}

// One kind's sweep: a device whose digest left the shadow is published (host) or claimed (client).
void SweepKind(coop::net::Session* s, FS::DeviceKind kind, bool host) {
    if (!FS::EnsureResolved(kind)) return;
    static std::vector<Device> devices;  // reused: the sweep must not allocate a list per second
    ReadDevices(kind, devices);
    for (const Device& dv : devices) {
        const DeviceKey key = dv.key;
        void* const d = dv.device;
        if (!d || !R::IsLive(d)) continue;
        if (eject_back::IsPending(key)) continue;  // the slot is the eject's until it ends; its interim emptiness is no claim
        uint64_t digest = 0;
        if (!FS::ReadDigest(kind, d, digest, ScopeOf(kind))) continue;
        auto it = g_shadow.find(key);
        if (it == g_shadow.end()) {
            // First sight primes silently: a prime is not an edge, and the joiner's own connect
            // set is what makes the two peers agree at the start.
            g_shadow[key] = digest;
            if (host && kind == FS::DeviceKind::Laptop) NoteLaptopOccupancy(d);
            continue;
        }
        if (!host && !g_haveCanonical[static_cast<uint8_t>(kind)]) {
            // Pre-canonical, every local difference is this peer's own save loading. Prime it
            // away rather than claiming it.
            g_shadow[key] = digest;
            continue;
        }
        const bool overdue = !host && AnswerOverdue(key, d);
        if (it->second == digest && !g_retry.count(key) && !overdue) continue;
        if (host) HostBroadcastOne(s, key, d);
        else      ClientClaim(s, key, d);
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    SetLaptopOccupancyHook(&PrimeQuadForLaptop);
    g_session.store(session, std::memory_order_release);
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    const uint64_t now = NowMs();
    if (now < g_nextSweep) return;
    g_nextSweep = now + kSweepMs;

    g_asm.Sweep(std::chrono::steady_clock::now(), std::chrono::seconds(10));
    eject_back::EnsureWatches();   // latched once all three are registered
    eject_back::RetryHeld();       // an eject the lane could not issue is issued once the watches are live

    const bool host = IsHost();
    if (host) DrainConnectRetries(s);

    for (FS::DeviceKind kind : kKinds) SweepKind(s, kind, host);
    ++g_sweeps;
}

void OnChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    if (!GT::IsGameThread()) {
        UE_LOGW("floppy_slot_sync: OnChunk off-game-thread -- dropping");
        return;
    }
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(p, senderSlot, blob)) return;
    if (blob.size() < 2) return;

    Reader r{blob.data(), blob.size()};
    const uint8_t op   = r.U8();
    const uint8_t kindB = r.U8();
    if (kindB >= ue_wrap::floppy_slot::kDeviceKindCount) {
        UE_LOGW("floppy_slot_sync: unknown device kind %u from slot %u -- dropped",
                static_cast<unsigned>(kindB), static_cast<unsigned>(senderSlot));
        return;
    }
    const auto kind = static_cast<FS::DeviceKind>(kindB);
    if (!FS::EnsureResolved(kind)) {
        UE_LOGW("floppy_slot_sync: chunk arrived before %u resolved -- dropped (the 1 Hz sweep "
                "and the connect set re-deliver)", static_cast<unsigned>(kindB));
        return;
    }
    std::vector<Device> devices;
    ReadDevices(kind, devices);
    const bool host = IsHost();

    if (op == kOpClaim) {
        if (!host) return;  // a client never takes another peer's claim; only the host's canonical
        bool warnNow = false;
        if (!RateAllows(senderSlot, warnNow)) {
            if (warnNow)
                UE_LOGW("floppy_slot_sync: slot %u past %d claims per %llu ms -- dropping until "
                        "the window turns", static_cast<unsigned>(senderSlot),
                        kMaxClaimsPerWindow, static_cast<unsigned long long>(kRateWindowMs));
            return;
        }
        const DeviceKey key{kind, r.U32()};
        void* const device = DeviceOf(devices, key);
        if (!r.ok || !device) {
            UE_LOGW("floppy_slot_sync: claim from slot %u names device %08x, which is none of the %zu here -- dropped",
                    static_cast<unsigned>(senderSlot), key.id, devices.size());
            return;
        }
        // The entry is what the host re-publishes, so the ceiling is the sender's own: an entry the host could apply
        // and then not pass on would leave it holding a disc no peer can be given.
        const size_t entryBytes = blob.size() - r.off + sizeof(uint32_t);  // the id is a part of the entry
        if (entryBytes > coop::disc_record::MaxBodyBytes()) {
            if (g_refusedOversize.insert(key).second)
                UE_LOGW("floppy_slot_sync: claim for device %08x from slot %u is %zu B, past the %zu B ceiling -- "
                        "refused (said once per device)",
                        key.id, static_cast<unsigned>(senderSlot), entryBytes, coop::disc_record::MaxBodyBytes());
            return;
        }
        Slot in;
        if (!ParseSlot(r, in)) {
            UE_LOGW("floppy_slot_sync: malformed claim from slot %u -- dropped",
                    static_cast<unsigned>(senderSlot));
            return;
        }
        // The type is the index the game's own eject spawns a disc class from, so a value its
        // list cannot answer for would have the box spawn from a null class and lose its
        // contents unrecoverably.
        if (!FS::IsSlotType(in.st.floppyType)) {
            UE_LOGW("floppy_slot_sync: claim from slot %u carries slot type %d, which no disc "
                    "class answers -- dropped", static_cast<unsigned>(senderSlot),
                    in.st.floppyType);
            return;
        }
        // [#39's report] A claim naming another disc than the holder is a second author of an occupied slot, which is how a
        // live run lost a disc's content. First wins: the holder stays and the claimant is answered with its canonical.
        Slot prev;
        const bool held = ReadSlotOf(kind, device, prev) && prev.st.floppyType >= 0;
        if (held && eject_back::JudgeClaim(key, senderSlot, prev, in) != eject_back::Claim::Take) {
            // The answer goes to every peer, the author too: each converges on the holder's canonical. MTA unicasts the refusal
            // to the requester alone (VEHICLE_ATTEMPT_FAILED, CGame.cpp:3150, :3340-3370); ours is the lane's one send path.
            HostBroadcastOne(s, key, device);
            return;
        }
        const std::wstring prevKey = held ? FS::ObjectDataKey(prev.c.objectData) : std::wstring();
        const std::wstring inKey = FS::ObjectDataKey(in.c.objectData);
        ApplySlot(key, device, in);
        UE_LOGI("floppy_slot_sync: HOST took slot claim (device=%08x type=%d rw=%d rows=%zu key "
                "'%ls') from slot %u -- answering with the canonical; the host's slot held type %d "
                "key '%ls' rows %zu", key.id, in.st.floppyType,
                in.st.readWrites, in.c.data.size(), inKey.c_str(),
                static_cast<unsigned>(senderSlot), prev.st.floppyType, prevKey.c_str(), prev.c.data.size());
        // The re-publish IS the acknowledgement, and it goes to the author too: if the host's own
        // copy differs from what the claim said, the author is the peer that most needs correcting.
        HostBroadcastOne(s, key, device);
        return;
    }

    if (op != kOpCanonical) return;
    if (host) {
        UE_LOGW("floppy_slot_sync: canonical received on the HOST from slot %u -- dropped",
                static_cast<unsigned>(senderSlot));
        return;
    }
    if (senderSlot != 0) {
        UE_LOGW("floppy_slot_sync: canonical from non-host slot %u -- dropped",
                static_cast<unsigned>(senderSlot));
        return;
    }
    const uint32_t gen = r.U32();
    const uint16_t count = r.U16();
    if (count > kMaxCanonicalDevices) {
        UE_LOGW("floppy_slot_sync: a canonical of %u device(s) is past the %u a message may name -- dropped",
                static_cast<unsigned>(count), static_cast<unsigned>(kMaxCanonicalDevices));
        return;
    }
    // Read the whole message before applying any of it: a device that does not parse, or an id named twice, refuses the
    // canonical. MTA's server does the same with a packet whose Read fails
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CPacketTranslator.cpp).
    struct Entry { uint32_t id; Slot slot; };
    std::vector<Entry> entries;
    for (uint16_t k = 0; k < count && r.ok; ++k) {
        const uint32_t id = r.U32();
        Slot in;
        if (!ParseSlot(r, in)) break;
        entries.push_back({id, std::move(in)});
    }
    const int read = static_cast<int>(entries.size());
    if (!r.ok || !FM::PageWellFormed(entries.data(), read, read)) {
        UE_LOGW("floppy_slot_sync: a canonical of %u device(s) is malformed (%d read; short, or an id twice) -- dropped whole",
                static_cast<unsigned>(count), read);
        return;
    }
    int applied = 0, skipped = 0, unchanged = 0, deferred = 0;
    bool deferredGen = false;   // the laptop's entry waits for its eject's end, and takes the generation then
    for (const Entry& entry : entries) {
        const DeviceKey key{kind, entry.id};
        const Slot& in = entry.slot;
        void* const device = DeviceOf(devices, key);
        if (!device) { ++skipped; continue; }
        if (!FS::IsSlotType(in.st.floppyType)) { ++skipped; continue; }
        // [#39's report] What this write replaces. A live run applied two inserts of one disc within a
        // second, the second from a peer that had only watched, and the host kept the later one.
        // The rows and the JSON are read only behind an occupied slot, as ApplySlot reads them.
        FS::Scalars prevSt{};
        Slot prev;
        const bool held = FS::ReadScalars(kind, device, prevSt) && prevSt.floppyType >= 0 &&
                          ReadSlotOf(kind, device, prev);
        // This peer's own disc is one it claimed (the answer is still owed), or one its slot holds that is not the disc it last
        // applied or claimed there (put in since, no claim has reported it). A row edit of the same disc is neither. Read before
        // anything writes the slot. A device this peer has applied nothing to yet -- the connect set's other blobs -- names none:
        // its slots are its own save's until the host has spoken.
        const bool awaited = g_awaiting.erase(key) != 0;
        const auto last = g_shadowDisc.find(key);
        const bool ownClaim = g_haveCanonical[kindB] &&
                              (awaited || (held && last != g_shadowDisc.end() && last->second != DiscIdentity(prev.c.objectData)));
        const auto take = eject_back::AtCanonical(key, device, held, prev, in, gen, ownClaim);
        if (take == eject_back::Take::Deferred) {
            ++deferred;
            deferredGen = deferredGen || kind == FS::DeviceKind::Laptop;
            continue;
        }
        const bool wrote = ApplySlot(key, device, in);
        eject_back::NoteLanding(key, take == eject_back::Take::Overwrite);
        if (!wrote) { ++unchanged; continue; }
        ++applied;
        if (!held || in.st.floppyType < 0) continue;
        const std::wstring prevKey = FS::ObjectDataKey(prev.c.objectData);
        const std::wstring inKey = FS::ObjectDataKey(in.c.objectData);
        UE_LOGI("floppy_slot_sync: CLIENT canonical wrote device=%08x type=%d key '%ls' rows %zu over "
                "an occupied slot: type %d key '%ls' rows %zu -- %s",
                key.id, in.st.floppyType, inKey.c_str(), in.c.data.size(),
                prev.st.floppyType, prevKey.c_str(), prev.c.data.size(),
                prevKey == inKey ? "OVERWROTE AN OCCUPIED SLOT (same key)"
                                 : "OVERWROTE AN OCCUPIED SLOT HOLDING ANOTHER DISC");
    }
    g_haveCanonical[kindB] = true;
    if (kind == FS::DeviceKind::Laptop && !deferredGen) SetLaptopGen(gen);
    if (applied || skipped || deferred)
        UE_LOGI("floppy_slot_sync: CLIENT applied canonical -- %d device(s) written, %d already "
                "matched, %d skipped, %d held for an eject (of %zu local)", applied, unchanged, skipped, deferred,
                devices.size());
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    g_connectRetry[peerSlot] = kMaxConnectTries;
    SendConnectSet(s, peerSlot);
}

uint32_t LaptopGeneration() { return LaptopGen(); }

bool LaptopOccupancySettled() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return true;  // no session: nobody to agree with
    constexpr auto kLaptop = FS::DeviceKind::Laptop;
    void* laptop = ue_wrap::laptop::EnsureResolved() ? ue_wrap::laptop::Instance() : nullptr;
    uint64_t d = 0;
    if (!laptop || !FS::EnsureResolved(kLaptop) || !FS::ReadDigest(kLaptop, laptop, d, FS::DigestScope::Occupancy))
        return false;
    const DeviceKey key{kLaptop, kLaptopId};
    auto it = g_shadow.find(key);
    if (it == g_shadow.end() || it->second != d) return false;  // an edge this lane has not taken yet
    if (IsHost()) return !g_retry.count(key);                     // published
    return g_haveCanonical[static_cast<uint8_t>(kLaptop)] && !g_awaiting.count(key);  // the host answered its claim
}

void DevClaimLaptopNow() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || IsHost()) return;
    SweepKind(s, FS::DeviceKind::Laptop, false);
}

namespace dev {
uint64_t Sweeps() { return g_sweeps; }

void ResendClaim(DeviceKey key) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || IsHost()) return;
    std::vector<Device> devices;
    ReadDevices(key.kind, devices);
    if (void* const d = DeviceOf(devices, key)) ClientClaim(s, key, d);
}
}  // namespace dev

void OnPeerGone(uint8_t senderSlot) {
    g_asm.ClearSlot(senderSlot);
    g_rate.erase(senderSlot);
}

void OnDisconnect() {
    ResetApplied();
    g_retry.clear();
    g_unsendable.clear();
    g_refusedOversize.clear();
    g_awaiting.clear();
    g_connectRetry.clear();
    eject_back::Reset();
    for (bool& have : g_haveCanonical) have = false;
    g_laptopGenDigest = 0;
    g_laptopGenKnown = false;
    g_rate.clear();
    g_asm.Clear();
    g_nextSweep = 0;
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::floppy_slot_sync
