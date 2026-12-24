// coop/interactables/server_upgrade_sync.cpp -- see coop/interactables/server_upgrade_sync.h.

#include "coop/interactables/server_upgrade_sync.h"

#include "coop/element/element.h"
#include "coop/interactables/server_farm.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/props/prop_lifecycle.h"  // DestroyLocalProp (echo-suppressed)

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <vector>

namespace coop::server_upgrade_sync {
namespace {

namespace SB = ue_wrap::serverbox;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace FM = coop::server_farm;
using Clock = std::chrono::steady_clock;
using coop::net::ServerUpgradeCanonicalPayload;
using coop::net::ServerUpgradeEntry;
using coop::net::ServerUpgradeOpPayload;

constexpr uint8_t kOpInstall   = 0;
constexpr uint8_t kOpTakeOut   = 1;
constexpr uint8_t kOpCanonical = coop::net::kServerUpgradeCanonical;
constexpr uint8_t kOpDeny      = 3;

UE_FACT_FN(kRowPlayerUsedOn, "server_upgrade_sync", L"serverBox_C", L"playerUsedOn", Declared);
UE_FACT_FN(kRowActionOptionIndex, "server_upgrade_sync", L"serverBox_C", L"actionOptionIndex", Declared);
constexpr int kTagInstall = 0x53555049;  // 'SUPI'
constexpr int kTagTakeOut = 0x5355504F;  // 'SUPO'

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watchTried = false;

// A level that arrived before the farm could be read (a joiner's world-ready racing its load) waits here, the newest
// for each box.
std::map<uint32_t, uint8_t> g_parked;
constexpr auto kParkedRetry = std::chrono::milliseconds(1000);
Clock::time_point g_nextParkedTry{};

// HOST: take-outs it refused, by sender, read by the client birth author to reap the prop the take-out
// handed over before its refusal landed. Bounded; the oldest record gives way.
struct DenyRec { uint8_t sender = 0xFF; Clock::time_point until{}; };
constexpr int kDenyRecs = 8;
constexpr auto kDenyTtl = std::chrono::seconds(10);
DenyRec g_denies[kDenyRecs];

bool g_due = false;      // HOST: levels moved with no verb to tell it; the canonical goes on the next tick
uint64_t g_adopted = 0;  // canonical pages written into this peer's boxes
std::map<uint32_t, uint64_t> g_adoptedBox;  // [dev] the same, by each box a page named
uint64_t g_passes = 0;   // [dev] ticks of this lane, for a drill that waits for one
HostCounts g_hostCounts{};  // [dev] client ops this host applied and refused
bool g_debugRefuse = false;  // [dev] the host refuses every client op

// CLIENT: the upgrade this peer's last take-out handed over, and the box it came from, so a refusal of that
// take-out removes exactly it.
ue_wrap::CachedObjRef g_handed;
uint32_t g_handedBox = 0;  // that box's id, 0 none

// The actor in the local player's hand, or null.
void* HeldActor() {
    void* pawn = coop::players::Registry::Get().Local();
    ue_wrap::engine::MainPlayerGrabState gs{};
    return (pawn && ue_wrap::engine::ReadMainPlayerGrabState(pawn, gs)) ? gs.holdingActor : nullptr;
}

// Every box's level, in pages, to one slot or to every client.
void HostBroadcastCanonical(coop::net::Session* s, int onlySlot = -1) {
    static std::vector<FM::Box> farm;  // game thread; reused
    FM::Read(farm);
    ServerUpgradeCanonicalPayload p{};
    p.op = kOpCanonical;
    for (size_t i = 0; i < farm.size(); ++i) {
        int32_t lvl = 0;
        if (!SB::ReadUpgrades(farm[i].box, lvl)) return;  // the level did not resolve: there is nothing to say
        ServerUpgradeEntry& e = p.boxes[p.count++];
        e.id = farm[i].id;
        e.level = static_cast<uint8_t>(lvl < 0 ? 0 : (lvl > SB::kMaxUpgrades ? SB::kMaxUpgrades : lvl));
        if (p.count < coop::net::kServerUpgradePageBoxes && i + 1 < farm.size()) continue;
        if (onlySlot >= 0)
            s->SendReliableToSlot(onlySlot, coop::net::ReliableKind::ServerUpgradeState, &p, sizeof(p));
        else
            s->SendReliable(coop::net::ReliableKind::ServerUpgradeState, &p, sizeof(p));
        p.count = 0;
        std::memset(p.boxes, 0, sizeof(p.boxes));
    }
}

// A refused op goes back to its author with the canonical behind it: the author's box left the canonical
// when its verb ran, and adopting it brings the two together again. MTA answers a refused element-data
// change the same way, with the server's value to that player alone
// (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2779, Packet_CustomData).
void SendDeny(coop::net::Session* s, uint8_t author, uint8_t refused, uint32_t box) {
    if (author == 0 || author >= coop::net::kMaxPeers) return;
    ServerUpgradeOpPayload d{};
    d.op = kOpDeny;
    d.refused = refused;
    d.id = box;
    s->SendReliableToSlot(author, coop::net::ReliableKind::ServerUpgradeState, &d, sizeof(d));
    HostBroadcastCanonical(s, author);
}

// Write a box's level and count the box as named by the host. True when the level moved.
bool Adopt(void* box, uint32_t id, uint8_t level) {
    ++g_adoptedBox[id];
    int32_t cur = 0;
    if (!SB::ReadUpgrades(box, cur) || cur == level) return false;
    return SB::WriteUpgrades(box, level);
}

void SayAdopted(int changed, int skipped) {
    ++g_adopted;
    if (changed || skipped)
        UE_LOGI("server_upgrade: canonical adopted -- %d box(es) moved, %d with no box here (n=%llu)", changed, skipped,
                static_cast<unsigned long long>(g_adopted));
}

// A well-formed page: written into the farm's boxes, or parked while the farm cannot be read.
void ApplyCanonical(const ServerUpgradeCanonicalPayload& p) {
    static std::vector<FM::Box> farm;  // game thread; reused
    FM::Read(farm);
    if (farm.empty()) {
        for (int i = 0; i < p.count; ++i) g_parked[p.boxes[i].id] = p.boxes[i].level;
        UE_LOGI("server_upgrade: canonical parked (servers unresolved)");
        return;
    }
    int changed = 0;
    const int skipped = FM::ApplyByName(farm, p.boxes, p.count, [&](void* box, const ServerUpgradeEntry& e) {
        if (Adopt(box, e.id, e.level)) ++changed;
    });
    for (int i = 0; i < p.count; ++i) g_parked.erase(p.boxes[i].id);  // an older parked level is behind this page
    SayAdopted(changed, skipped);
}

// The two verbs, each body's entry reading its box's level and its exit sending what it changed. Neither
// runs the other, but a body can nest inside another watched body of the same box, so after a send every
// enclosing body's snapshot of that box moves to the level as sent, and a change is sent once.
struct InFlight {
    int     depth;  // the body's place on the gate's chain of watched bodies
    void*   stack;
    void*   box;
    int32_t before;
    void*   heldBefore;  // the local player's hand at the entry
};
std::vector<InFlight> g_inFlight;  // game thread only

// The gate's own chain is the scope: an entry at `depth` or deeper belongs to a body that ended without
// its exit (another watcher's Cancel, or a fault the firewall absorbed, skips every exit).
void DropFrom(int depth) {
    while (!g_inFlight.empty() && g_inFlight.back().depth >= depth) g_inFlight.pop_back();
}

sg::Verdict OnVerbPre(const sg::Call& call) {
    DropFrom(call.depth);
    int32_t lvl = 0;
    if (call.object && SB::ReadUpgrades(call.object, lvl))
        g_inFlight.push_back({call.depth, call.stack, call.object, lvl, HeldActor()});
    return sg::Verdict::Run;
}

void OnVerbPost(const sg::Call& call) {
    DropFrom(call.depth + 1);
    if (g_inFlight.empty() || g_inFlight.back().depth != call.depth || g_inFlight.back().stack != call.stack)
        return;  // its entry read no level
    const InFlight f = g_inFlight.back();
    g_inFlight.pop_back();
    int32_t live = 0;
    if (!SB::ReadUpgrades(f.box, live) || live == f.before) return;
    for (InFlight& outer : g_inFlight)
        if (outer.box == f.box) outer.before = live;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    const uint32_t box = FM::IdOf(f.box);
    if (s->role() == coop::net::Role::Host) {
        UE_LOGI("server_upgrade: host box=%08x %d -> %d at its verb -- canonical broadcast", box, f.before, live);
        HostBroadcastCanonical(s);
        return;
    }
    if (box == 0) {
        UE_LOGW("server_upgrade: a box with no id in the farm moved %d -> %d -- not sent", f.before, live);
        return;
    }
    ServerUpgradeOpPayload p{};
    p.op = live > f.before ? kOpInstall : kOpTakeOut;
    p.id = box;
    if (p.op == kOpTakeOut) {
        // The take-out hands the player a new upgrade; with full hands it stays in the world at the player.
        void* held = HeldActor();
        g_handed.Reset();
        if (held && held != f.heldBefore && SB::IsUpgradeClass(R::ClassOf(held))) g_handed.Set(held);
        g_handedBox = box;
    }
    s->SendReliableToSlot(0, coop::net::ReliableKind::ServerUpgradeState, &p, sizeof(p));
    UE_LOGI("server_upgrade: local %s box=%08x (%d -> %d) -- op to host", p.op == kOpInstall ? "INSTALL" : "TAKE-OUT",
            box, f.before, live);
}

void RecordDeny(uint8_t sender) {
    const auto now = Clock::now();
    DenyRec* slot = &g_denies[0];
    for (auto& d : g_denies) {
        if (d.sender == 0xFF || now >= d.until) { slot = &d; break; }
        if (d.until < slot->until) slot = &d;  // the bound: the oldest record gives way
    }
    *slot = {sender, now + kDenyTtl};
}

// The upgrade a refused take-out handed this client is a ghost. In the hand it goes as the box's own install
// consumes a held upgrade, its hand actor destroyed; left in the world (full hands) the host reaps its birth,
// and here the untracked upgrades in reach of this player go.
void ClientRemoveTakeOutGhost(uint32_t box) {
    void* handed = (box != 0 && g_handedBox == box) ? g_handed.Get() : nullptr;
    g_handed.Reset();
    g_handedBox = 0;
    if (handed && handed == HeldActor()) {
        ue_wrap::engine::DestroyActor(handed);
        UE_LOGW("server_upgrade: take-out at box=%08x refused by the host -- the upgrade it handed over removed", box);
        return;
    }
    void* pawn = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!pawn || !ue_wrap::engine::TryGetActorLocation(pawn, at)) return;
    struct Ctx { ue_wrap::FVector at; int swept; } ctx{at, 0};
    SB::ForEachUpgrade([](void* c, void* obj) {
        auto* x = static_cast<Ctx*>(c);
        if (obj == HeldActor()) return;
        if (coop::prop_element_tracker::GetPropElementIdForActor(obj) != coop::element::kInvalidId) return;
        ue_wrap::FVector p{};
        if (!ue_wrap::engine::TryGetActorLocation(obj, p)) return;
        const float dx = p.X - x->at.X, dy = p.Y - x->at.Y, dz = p.Z - x->at.Z;
        if (dx * dx + dy * dy + dz * dz > 500.f * 500.f) return;
        coop::prop_lifecycle::DestroyLocalProp(obj, /*deferred*/ true);
        ++x->swept;
    }, &ctx);
    UE_LOGW("server_upgrade: take-out at box=%08x refused by the host -- swept %d untracked upgrade(s) in reach", box,
            ctx.swept);
}

void HostApplyOp(coop::net::Session* s, const ServerUpgradeOpPayload& p, uint8_t senderSlot) {
    static std::vector<FM::Box> farm;  // game thread; reused
    FM::Read(farm);
    if (farm.empty()) {
        // Nothing to answer with: its author's box stays where its verb left it until the next canonical.
        UE_LOGW("server_upgrade: host op=%u box=%08x from slot %u declined (servers unresolved)", p.op, p.id,
                senderSlot);
        return;
    }
    void* const box = FM::In(farm, p.id);
    if (!box) {
        UE_LOGW("server_upgrade: host op=%u box=%08x from slot %u -- no such box, refused", p.op, p.id, senderSlot);
        HostBroadcastCanonical(s, senderSlot);
        return;
    }
    int32_t lvl = 0;
    if (!SB::ReadUpgrades(box, lvl)) {
        HostBroadcastCanonical(s, senderSlot);
        return;
    }
    if (p.op == kOpInstall) {
        if (lvl >= SB::kMaxUpgrades || g_debugRefuse) {
            // Two peers installed into one box at its last free place and this op came second: refuse and
            // refund the upgrade where its author stands; the host's spawn watcher expresses it to every peer.
            SendDeny(s, senderSlot, p.op, p.id);
            ++g_hostCounts.refused;
            ue_wrap::FVector at{};
            coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(senderSlot);
            void* body = rp ? rp->GetActor() : nullptr;
            bool placed = body && ue_wrap::engine::TryGetActorLocation(body, at);
            if (!placed && ue_wrap::engine::TryGetActorLocation(box, at)) {
                at.Z += 80.f;
                placed = true;
            }
            void* refund = placed ? SB::SpawnUpgradeProp(at) : nullptr;
            UE_LOGW("server_upgrade: install box=%08x from slot %u -- %s, denied + refund %s", p.id, senderSlot,
                    g_debugRefuse ? "the refusal probe" : "the box is full", refund ? "spawned" : "NOT spawned (item lost)");
            return;
        }
        ++lvl;
    } else {
        if (lvl <= 0 || g_debugRefuse) {
            // Raced: the box was emptied first. Its author's handed-over prop is a ghost.
            RecordDeny(senderSlot);
            SendDeny(s, senderSlot, p.op, p.id);
            ++g_hostCounts.refused;
            UE_LOGW("server_upgrade: take-out box=%08x from slot %u -- %s, deny sent", p.id, senderSlot,
                    g_debugRefuse ? "the refusal probe" : "raced (the box is empty)");
            return;
        }
        --lvl;
    }
    if (!SB::WriteUpgrades(box, lvl)) {
        UE_LOGW("server_upgrade: host write failed -- op=%u box=%08x not applied", p.op, p.id);
        HostBroadcastCanonical(s, senderSlot);
        return;
    }
    HostBroadcastCanonical(s);
    if (p.op == kOpInstall) ++g_hostCounts.installs;
    else ++g_hostCounts.takeOuts;
    UE_LOGI("server_upgrade: host applied %s box=%08x from slot %u -> %d -- canonical broadcast",
            p.op == kOpInstall ? "install" : "take-out", p.id, senderSlot, lvl);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    const bool install = sg::WatchName(kRowPlayerUsedOn, kTagInstall, &OnVerbPre, &OnVerbPost);
    const bool takeOut = sg::WatchName(kRowActionOptionIndex, kTagTakeOut, &OnVerbPre, &OnVerbPost);
    if (install && takeOut)
        UE_LOGI("server_upgrade_sync: the install and take-out watches are registered");
    else
        UE_LOGE("server_upgrade_sync: a watch was refused (install=%d take-out=%d) -- an upgrade op runs on its own machine",
                install ? 1 : 0, takeOut ? 1 : 0);
}

void Tick() {
    ++g_passes;
    if (!g_due && g_parked.empty()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (g_due) {
        g_due = false;
        HostBroadcastCanonical(s);
    }
    if (g_parked.empty()) return;
    const auto now = Clock::now();
    if (now < g_nextParkedTry) return;
    g_nextParkedTry = now + kParkedRetry;
    static std::vector<FM::Box> farm;  // game thread; reused
    FM::Read(farm);
    if (farm.empty()) return;
    int changed = 0, skipped = 0;
    for (const auto& [id, level] : g_parked) {
        void* const box = FM::In(farm, id);
        if (!box) ++skipped;
        else if (Adopt(box, id, level)) ++changed;
    }
    g_parked.clear();
    UE_LOGI("server_upgrade: parked canonical applied once the servers resolved");
    SayAdopted(changed, skipped);
}

void MarkDue() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->connected() && s->role() == coop::net::Role::Host) g_due = true;
}

void OnOp(const ServerUpgradeOpPayload& p, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    const bool isHost = (s->role() == coop::net::Role::Host);
    switch (p.op) {
    case kOpDeny:
        if (isHost || senderSlot != 0) return;
        if (p.refused == kOpInstall)
            UE_LOGW("server_upgrade: install box=%08x refused by the host -- its refund comes from the host",
                    p.id);
        else
            ClientRemoveTakeOutGhost(p.id);
        return;
    case kOpInstall:
    case kOpTakeOut:
        if (!isHost) {
            UE_LOGW("server_upgrade: op=%u reached a client -- dropping", p.op);
            return;
        }
        HostApplyOp(s, p, senderSlot);
        return;
    default:
        return;
    }
}

void OnCanonical(const ServerUpgradeCanonicalPayload& p, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() == coop::net::Role::Host) return;  // the host IS the canonical
    if (senderSlot != 0) {
        UE_LOGW("server_upgrade: canonical from non-host slot=%u -- dropping", senderSlot);
        return;
    }
    if (!FM::PageWellFormed(p.boxes, p.count, coop::net::kServerUpgradePageBoxes)) {
        UE_LOGW("server_upgrade: a canonical page of %u box(es) is malformed (past %d, or an id twice) -- refused",
                p.count, coop::net::kServerUpgradePageBoxes);
        return;
    }
    ApplyCanonical(p);
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    HostBroadcastCanonical(s, slot);
}

bool HostShouldReapUpgradeBirth(uint8_t senderSlot) {
    const auto now = Clock::now();
    for (auto& d : g_denies) {
        if (d.sender == senderSlot && now < d.until) {
            d = DenyRec{};  // one reap per refusal
            UE_LOGW("server_upgrade: an upgrade born on slot %u after its take-out was refused -- reaped",
                    senderSlot);
            return true;
        }
    }
    return false;
}

uint64_t CanonicalsAdopted(uint32_t id) {
    const auto it = g_adoptedBox.find(id);
    return it == g_adoptedBox.end() ? 0 : it->second;
}

uint64_t DevPasses() { return g_passes; }

HostCounts HostOpCounts() {
    return g_hostCounts;
}

void DebugRefuseOps(bool on) {
    if (on != g_debugRefuse) UE_LOGI("server_upgrade: [dev] the host %s client ops", on ? "refuses" : "applies");
    g_debugRefuse = on;
}

void OnDisconnect() {
    g_inFlight.clear();
    g_handed.Reset();
    g_handedBox = 0;
    g_parked.clear();
    g_due = false;
    for (auto& d : g_denies) d = DenyRec{};
    g_adopted = 0;
    g_adoptedBox.clear();
    g_hostCounts = HostCounts{};
    g_debugRefuse = false;
}

}  // namespace coop::server_upgrade_sync
