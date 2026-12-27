// coop/world/fuse_tower_rows.cpp -- see coop/world/fuse_tower_rows.h.

#include "coop/world/fuse_tower_rows.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/player/slot_mask.h"
#include "coop/world/fuse_tower_kind.h"
#include "coop/world/fuse_tower_ops.h"  // the acknowledgements, and my untaken claims

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>

namespace coop::fuse_tower_rows {
namespace {

namespace FK = coop::fuse_tower_kind;
namespace R  = ue_wrap::reflection;
using coop::net::FuseTowerPayload;
using coop::net::FuseTowerRow;
using coop::net::kFuseTowers;

std::atomic<coop::net::Session*> g_session{nullptr};

coop::net::Session* Connected() {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->connected()) ? s : nullptr;
}

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// A tower that was not there, or a kept row's tower that has not resolved, is looked for again at most this often:
// the radio tower is the gamemode's, which no class-set move announces.
constexpr uint64_t kLookupMs = 1000;

// This world's towers, by (kind, id); re-read when one dies or the class set moves, and, while there are none or
// the radio tower is missing, once a second.
FK::Tower g_towers[kFuseTowers] = {};
R::SlotId g_towerSlots[kFuseTowers];  // each tower's, taken at the read
int32_t   g_towerCount = 0;
uint64_t  g_classVersion = ~0ull;
uint64_t  g_lookMs = 0;

bool HaveRadio() {
    for (int32_t i = 0; i < g_towerCount; ++i)
        if (g_towers[i].kind == FK::Kind::Radio) return true;
    return false;
}

bool Towers(bool force = false) {
    const uint64_t v = ue_wrap::object_index::ClassSetVersion();
    bool stale = force || v != g_classVersion;
    for (int32_t i = 0; !stale && i < g_towerCount; ++i) stale = !R::IsLiveAt(g_towers[i].obj, g_towerSlots[i]);
    if (!stale && (g_towerCount <= 0 || !HaveRadio())) stale = NowMs() - g_lookMs >= kLookupMs;
    if (stale) {
        const int32_t n = FK::ReadAll(g_towers, kFuseTowers);
        g_towerCount = n < 0 ? 0 : n;
        for (int32_t i = 0; i < g_towerCount; ++i) g_towerSlots[i] = R::SlotOf(g_towers[i].obj);
        g_classVersion = v;
        g_lookMs = NowMs();
    }
    return g_towerCount > 0;
}

void* TowerById(FK::Kind kind, int32_t id) {
    for (int32_t i = 0; i < g_towerCount; ++i)
        if (g_towers[i].kind == kind && g_towers[i].id == id) return g_towers[i].obj;
    return nullptr;
}

bool ReadRows(FuseTowerPayload& p) {
    if (!Towers()) return false;
    p.op = coop::net::kFuseTowerOpRows;
    p.count = 0;
    for (int32_t i = 0; i < g_towerCount && p.count < kFuseTowers; ++i)
        if (FK::ReadRow(g_towers[i], p.rows[p.count])) ++p.count;
    return p.count > 0;
}

bool SameRows(const FuseTowerPayload& a, const FuseTowerPayload& b) {
    return a.count == b.count && std::memcmp(a.rows, b.rows, sizeof(FuseTowerRow) * a.count) == 0;
}

// ---- the host ------------------------------------------------------------------------------------------------

FuseTowerPayload g_lastSent{};
bool     g_haveSent = false;
bool     g_acksDirty = false;
coop::players::SlotMask g_owed;
coop::roster_ledger::PerSlotState<bool> g_answerOwed;  // a refusal's answer, owed to this slot alone; leaves with it
uint64_t g_broadcasts = 0;

// The rows with `slot`'s acknowledgement and its oldest refused claim, to it alone. That claim is told once the send
// was taken, and leaves the slot's queue. False when the send was not taken.
bool SendTo(coop::net::Session* s, int slot, FuseTowerPayload& p) {
    coop::fuse_tower_ops::FillAcks(p, slot);
    if (!s->SendReliableToSlot(slot, coop::net::ReliableKind::FuseTowerState, &p, sizeof(p))) return false;
    coop::fuse_tower_ops::RefusedTold(static_cast<uint8_t>(slot));
    return true;
}

// The rows to `onlySlot`, or to every peer when a tower or an acknowledgement changed since the last broadcast. False
// when the towers did not read, or the send to `onlySlot` was not taken. A broadcast carries no refused claim (only a
// slot's own answer does) and reports true whether or not a send took: the rows go again when they next change.
bool HostSendRows(coop::net::Session* s, int onlySlot = -1) {
    FuseTowerPayload p{};
    if (!ReadRows(p)) return false;
    if (onlySlot >= 0) return SendTo(s, onlySlot, p);
    coop::fuse_tower_ops::FillAcks(p, -1);
    if (!g_acksDirty && g_haveSent && SameRows(p, g_lastSent)) return true;
    s->SendReliable(coop::net::ReliableKind::FuseTowerState, &p, sizeof(p));
    if (++g_broadcasts <= 3 || !SameRows(p, g_lastSent))
        UE_LOGI("fuse_tower: host rows #%llu (%u towers)", static_cast<unsigned long long>(g_broadcasts), p.count);
    g_lastSent = p;
    g_haveSent = true;
    g_acksDirty = false;
    return true;
}

// The answers owed to refused senders, each to its slot alone and one for each refused claim, from one read of the
// towers; what they could not be read for, or a send did not take, stays owed for the next tick.
void HostPayAnswers(coop::net::Session* s) {
    bool any = false;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) any = any || g_answerOwed[slot];
    FuseTowerPayload p{};
    if (!any || !ReadRows(p)) return;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (!g_answerOwed[slot]) continue;
        bool sent;
        do sent = SendTo(s, slot, p);
        while (sent && coop::fuse_tower_ops::RefusedPending(static_cast<uint8_t>(slot)));
        if (sent) g_answerOwed[slot] = false;
    }
}

void HostServeOwed(coop::net::Session* s) {
    if (g_owed.None() || !Towers()) return;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
        if (g_owed.Has(slot)) {
            HostSendRows(s, slot);
            UE_LOGI("fuse_tower: host sent slot %d every tower's row at its world-ready", slot);
        }
    g_owed.ClearAll();
}

// ---- a client ------------------------------------------------------------------------------------------------

FuseTowerPayload g_rows{};
bool     g_haveRows = false;
bool     g_rowsWaiting = false;
bool     g_applying = false;
bool     g_sizeWarned[coop::net::kFuseTowerKinds] = {};  // a puzzle sized otherwise here, said once per kind
uint64_t g_applied = 0;
uint64_t g_waitLookMs = 0;
Edges    g_edges[coop::net::kFuseTowerKinds];  // the changes applied, per kind of tower

// The host's last row of each tower, by (kind, id), kept until its tower resolves and applied then: a tower may
// resolve long after the rows came (the radio tower is the gamemode's), and each is applied on its own. A tower's
// first applied row is its state, not a player's act, so its changes make no sound of their own; a tower that is
// another object than the one the row last went to (a world reload, a replaced actor) starts over as a first row.
struct Kept {
    bool                  used = false;
    bool                  pending = false;   // a row the tower has not taken yet
    bool                  applied = false;   // a row has been applied to this tower
    uint8_t               appliedFlags = 0;  // the flags of the row last applied
    bool                  firstApplied = false;  // the first row this tower took: its flags are kept in firstFlags
    uint8_t               firstFlags = 0;
    ue_wrap::CachedObjRef tower;             // the object the row last went to
    int8_t                panelFailTarget = -1;  // the way a retract that did not reach the game was last said (-1 none)
    bool                  panelOwed = false;     // the panel's ask was skipped (no local player): made again, see Tick
    FuseTowerRow          row{};
};
Kept g_kept[kFuseTowers];

Kept* KeptFor(const FuseTowerRow& r) {
    Kept* spare = nullptr;
    for (Kept& k : g_kept) {
        if (k.used && k.row.kind == r.kind && k.row.id == r.id) return &k;
        if (!k.used && !spare) spare = &k;
    }
    if (!spare) return nullptr;
    *spare = Kept{};
    spare->used = true;
    spare->row = r;
    return spare;
}

// One coordinate tower's panel brought toward the host's row, through the tower's own retract. Two events drive it,
// never a clock: the host's row landing on the tower (ApplyOne), and the panel's montage reaching its "finish" notify
// (OnPanelFinished), which settles `opened` and `isAnim`. A row that lands while the client's own montage runs asks
// nothing: that montage's finish notify asks next. A retract that did not reach the game is no ask; it is said once
// for a tower and a way, naming the piece that was missing, and is not made again: a missing function, frame, part or
// hit does not heal.
// An ask skipped because the local player does not exist yet is owed: the once-a-second look-up in Tick (the lane's
// third driver, beside the two events) makes it again. A missing local player has no event we watch.
void ConvergeOne(FK::Kind kind, void* tower, Kept& k) {
    if (kind != FK::Kind::Coordinate) return;  // the radio tower has no panel
    // [dev] the control of tower_drill's panel legs: this client brings no panel to the host's.
    static const bool off = coop::config::ResolveFlag(::coop::config_registry::rows::fuse_panel_converge_off);
    if (off) return;
    void* player = coop::players::Registry::Get().Local();
    if (!player) {
        k.panelOwed = g_rowsWaiting = true;
        return;
    }
    const bool wasApplying = g_applying;
    g_applying = true;  // the retract is the rows', not a player's: the use gate lets it through
    bool opens = false;
    const char* why = "";
    const FK::PanelAsk ask = FK::ConvergePanel(kind, tower, player, k.row, opens, why);
    g_applying = wasApplying;
    k.panelOwed = false;
    if (ask == FK::PanelAsk::None) return;
    if (ask == FK::PanelAsk::Failed) {
        if (k.panelFailTarget == (opens ? 1 : 0)) return;
        k.panelFailTarget = opens ? 1 : 0;
        UE_LOGW("fuse_tower: tower %d's panel retract did not reach the game (%s) -- not asked again", k.row.id, why);
        return;
    }
    k.panelFailTarget = -1;
    ++g_edges[coop::net::kFuseTowerKindCoordinate].panels;
    UE_LOGI("fuse_tower: tower %d's panel %s as the host's (retract ran=1)", k.row.id, opens ? "opens" : "closes");
}

// One tower brought to the host's row with my untaken claims on it, each change made as the tower's own graph
// makes it, so it paints, sounds and animates as the host's did.
void ApplyOne(FK::Kind kind, void* tower, Kept& k) {
    if (!k.tower.Is(tower)) {
        k.tower.Set(tower);
        k.applied = false;
        k.appliedFlags = 0;
        k.firstApplied = false;
        k.firstFlags = 0;
        k.panelFailTarget = -1;
        k.panelOwed = false;
    }
    FuseTowerRow c = k.row;
    coop::fuse_tower_ops::Overlay(c);
    FK::ApplyCtx ctx;
    ctx.live = k.applied;
    ctx.prevFlags = k.appliedFlags;
    ctx.edges = &g_edges[k.row.kind];
    ctx.sizeWarned = &g_sizeWarned[k.row.kind];
    FK::ApplyRow(kind, tower, c, ctx);
    k.applied = true;
    k.pending = false;
    k.appliedFlags = c.flags;
    if (!k.firstApplied) {
        k.firstApplied = true;
        k.firstFlags = c.flags;
    }
    ConvergeOne(kind, tower, k);
}

bool AnyPanelOwed() {
    for (const Kept& k : g_kept)
        if (k.used && k.panelOwed) return true;
    return false;
}

// The panels whose ask was owed, asked again for the tower the row went to; a row still pending goes through ApplyAll. A
// tower that has gone owes nothing (a returning one arrives with a row or ReapplyKept, which ask), and a tower that is
// another object than the row last went to takes the row again through ApplyAll, which adopts it first.
void AskOwedPanels() {
    for (Kept& k : g_kept) {
        if (!k.used || !k.panelOwed || k.pending) continue;
        const auto kind = static_cast<FK::Kind>(k.row.kind);
        void* const t = TowerById(kind, k.row.id);
        if (!t) k.panelOwed = false;
        else if (!k.tower.Is(t)) k.pending = true;
        else ConvergeOne(kind, t, k);
    }
}

void ApplyAll() {
    Towers();
    bool waiting = false, any = false;
    g_applying = true;
    for (Kept& k : g_kept) {
        if (!k.used || !k.pending) continue;
        const auto kind = static_cast<FK::Kind>(k.row.kind);
        void* t = TowerById(kind, k.row.id);
        if (!t) {
            waiting = true;
            continue;
        }
        ApplyOne(kind, t, k);
        any = true;
    }
    g_applying = false;
    g_rowsWaiting = waiting || AnyPanelOwed();
    if (any) ++g_applied;
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    auto* s = Connected();
    if (!s) return;
    if (s->role() == coop::net::Role::Host) {
        HostServeOwed(s);
        HostSendRows(s);
        HostPayAnswers(s);
        return;
    }
    if (!g_haveRows || coop::fuse_tower_ops::RedOpen()) return;
    if (g_rowsWaiting) {
        // A kept row whose tower has not resolved, or a panel ask that is owed: the towers are looked up again, once a second.
        const uint64_t now = NowMs();
        if (now - g_waitLookMs >= kLookupMs) {
            g_waitLookMs = now;
            Towers(true);
            AskOwedPanels();
            ApplyAll();
        }
    }
}

void OnRows(const FuseTowerPayload& p) {
    const uint8_t me = coop::players::Registry::Get().LocalPeerId();
    if (me < coop::net::kMaxPeers) coop::fuse_tower_ops::OnAcks(p.ack[me], p.refused[me]);
    g_rows = p;
    g_rows.count = static_cast<uint8_t>(std::min<int>(p.count, kFuseTowers));
    g_haveRows = true;
    for (int i = 0; i < g_rows.count; ++i)
        if (Kept* k = KeptFor(g_rows.rows[i])) {
            k->row = g_rows.rows[i];
            k->pending = true;
        }
    if (coop::fuse_tower_ops::RedOpen()) return;  // [dev] the control: kept for the drill's read, never applied
    ApplyAll();
}

void AdmitRows(FuseTowerPayload& p) {
    // One warning per kind of fault: a host that sends one sends it every tick.
    static bool warned[6] = {};
    int kept = 0;
    const int n = std::min<int>(p.count, kFuseTowers);
    for (int i = 0; i < n; ++i) {
        const FuseTowerRow& r = p.rows[i];
        int fault = -1;
        const char* what = nullptr;
        if (r.kind >= coop::net::kFuseTowerKinds) { fault = 0; what = "a kind that is neither tower"; }
        else if (r.lightCount > coop::net::kFuseTowerMaxLights) { fault = 1; what = "more lights than a puzzle has"; }
        else if (r.fuseCount > coop::net::kFuseTowerMaxFuses) { fault = 2; what = "more fuses than a row holds"; }
        else if (r.kind == coop::net::kFuseTowerKindRadio &&
                 (r.flags & (coop::net::kFuseTowerOpened | coop::net::kFuseTowerAnim))) {
            fault = 3;
            what = "panel flags on the radio tower's row";
        } else if (r.kind == coop::net::kFuseTowerKindRadio && r.id != 0) {
            fault = 4;
            what = "an id on the radio tower's row (there is one radio tower, id 0)";
        } else {
            for (int f = 0; f < r.fuseCount && fault < 0; ++f)
                if (r.fuses[f] > 2) { fault = 5; what = "a fuse that is neither empty, good nor blown"; }
        }
        if (fault >= 0) {
            if (!warned[fault]) {
                warned[fault] = true;
                UE_LOGW("fuse_tower: the host's rows carry %s -- that row is dropped", what);
            }
            continue;
        }
        if (kept != i) p.rows[kept] = r;
        ++kept;
    }
    p.count = static_cast<uint8_t>(kept);
}

void QueueConnectBroadcastForSlot(int slot) {
    auto* s = Connected();
    if (!s || s->role() != coop::net::Role::Host || slot <= 0 || slot >= coop::net::kMaxPeers) return;
    g_owed.Set(slot);
    HostServeOwed(s);
    if (g_owed.Has(slot)) UE_LOGI("fuse_tower: slot %d's rows wait for the host's towers to resolve", slot);
}

void HostSendNow() {
    g_acksDirty = true;
    if (auto* s = Connected(); s && s->role() == coop::net::Role::Host) HostSendRows(s);
}

void HostAnswerOwed(uint8_t slot) {
    if (slot > 0 && slot < coop::net::kMaxPeers) g_answerOwed[slot] = true;
}

bool Applying() { return g_applying; }

bool LastRows(FuseTowerPayload& out) {
    if (!g_haveRows) return false;
    out = g_rows;
    return true;
}

bool RowApplied(uint8_t kind, int32_t id) {
    for (const Kept& k : g_kept)
        if (k.used && k.row.kind == kind && k.row.id == id) return k.applied && !k.pending;
    return false;
}

bool PanelOwed(uint8_t kind, int32_t id) {
    for (const Kept& k : g_kept)
        if (k.used && k.row.kind == kind && k.row.id == id) return k.panelOwed;
    return false;
}

Edges AppliedEdges(uint8_t kind) { return kind < coop::net::kFuseTowerKinds ? g_edges[kind] : Edges{}; }

bool FirstAppliedFlags(uint8_t kind, int32_t id, uint8_t& flags) {
    for (const Kept& k : g_kept)
        if (k.used && k.row.kind == kind && k.row.id == id && k.firstApplied) {
            flags = k.firstFlags;
            return true;
        }
    return false;
}

void ReapplyKept(uint8_t kind, int32_t id) {
    if (!g_haveRows) return;
    for (Kept& k : g_kept)
        if (k.used && k.row.kind == kind && k.row.id == id) {
            // The tower wrote a fresh puzzle or fuses: the host's row goes onto it again as the tower's first, with
            // no sound, at the next tick.
            k.pending = true;
            k.applied = false;
            k.appliedFlags = 0;
            g_rowsWaiting = true;
            g_waitLookMs = 0;
        }
}

void OnPanelFinished(uint8_t kind, int32_t id, void* tower) {
    if (!g_haveRows) return;
    for (Kept& k : g_kept)
        if (k.used && k.row.kind == kind && k.row.id == id) {
            ConvergeOne(static_cast<FK::Kind>(kind), tower, k);
            return;
        }
}

void OnDisconnect() {
    if (g_broadcasts || g_applied)
        UE_LOGI("fuse_tower: session end -- rows broadcast %llu, applied %llu",
                static_cast<unsigned long long>(g_broadcasts), static_cast<unsigned long long>(g_applied));
    g_lastSent = FuseTowerPayload{};
    g_rows = FuseTowerPayload{};
    g_haveSent = g_acksDirty = g_haveRows = g_rowsWaiting = g_applying = false;
    for (bool& w : g_sizeWarned) w = false;
    g_owed.ClearAll();
    for (int slot = 0; slot < g_answerOwed.size(); ++slot) g_answerOwed[slot] = false;
    g_broadcasts = g_applied = 0;
    for (Edges& e : g_edges) e = Edges{};
    for (Kept& k : g_kept) k = Kept{};
    g_waitLookMs = g_lookMs = 0;
    g_towerCount = 0;
    g_classVersion = ~0ull;
}

}  // namespace coop::fuse_tower_rows
