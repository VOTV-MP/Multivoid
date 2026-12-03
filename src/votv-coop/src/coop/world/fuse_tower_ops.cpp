// coop/world/fuse_tower_ops.cpp -- see coop/world/fuse_tower_ops.h.

#include "coop/world/fuse_tower_ops.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_lifecycle.h"  // a refused pull's fuse reaped
#include "coop/props/remote_prop.h"     // the destroys this host applies: a spent fuse
#include "coop/session/net_pump.h"      // IsInAnnouncedWorld
#include "coop/world/fuse_tower_kind.h"
#include "coop/world/fuse_tower_host.h"
#include "coop/world/fuse_tower_rows.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // what the local player holds
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::fuse_tower_ops {
namespace {

namespace FK = coop::fuse_tower_kind;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
using coop::net::FuseTowerPayload;

std::atomic<coop::net::Session*> g_session{nullptr};

coop::net::Session* Connected() {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->connected()) ? s : nullptr;
}

bool IsClient(coop::net::Session* s) { return s && s->role() == coop::net::Role::Client; }

uint64_t g_rollsRefused = 0;
bool     g_shortWarned = false;

// ---- a client ------------------------------------------------------------------------------------------------

// My claims the host has not answered, oldest first.
struct Claim { uint16_t seq; uint8_t op; FK::Kind kind; int32_t tower; uint8_t slot; };
std::vector<Claim> g_claims;
uint16_t g_seq = 0;
uint16_t g_lastAck = 0;
uint64_t g_sent = 0, g_reaped = 0, g_claimsCapped = 0;
// The use and the insert in flight: the fuse slot the pre saw it would move.
void*   g_pullTower = nullptr;
int32_t g_pullSlot = -1;
void*   g_insertTower = nullptr;
int32_t g_insertSlot = -1;

// A pull or an insert whose fuse this client's own game moved is a claim the rows answer; an insert the gate
// cancelled (the two easiest difficulties) moved nothing here and claims nothing.
void ClientSend(coop::net::Session* s, uint8_t op, FK::Kind kind, int32_t tower, int32_t index, bool claim = true) {
    FuseTowerPayload p{};
    p.op = op;
    p.kind = static_cast<uint8_t>(kind);
    p.tower = tower;
    p.index = static_cast<uint8_t>(std::max(index, 0));
    if (++g_seq == 0) ++g_seq;  // 0 is the rows' "no refusal", never a claim's seq
    p.seq = g_seq;
    if (claim && IsClaim(op)) g_claims.push_back({p.seq, op, kind, tower, p.index});
    s->SendReliableToSlot(0, coop::net::ReliableKind::FuseTowerState, &p, sizeof(p));
    ++g_sent;
    UE_LOGI("fuse_tower: local %s of tower %d (index %d, seq %u) -- sent to the host", OpName(op), tower, index,
            p.seq);
}

// A pull or an insert past the claims a client may keep unanswered is refused at its own gate: its act does not run
// and nothing moves. Said for the first few, then every hundredth.
bool ClaimsFull() {
    if (g_claims.size() < kMaxUnansweredClaims) return false;
    if (++g_claimsCapped <= 3 || g_claimsCapped % 100 == 0)
        UE_LOGW("fuse_tower: %zu of my fuse claims are unanswered by the host -- this pull or insert is refused here "
                "(%llu so far)", g_claims.size(), static_cast<unsigned long long>(g_claimsCapped));
    return true;
}

// A refused pull: the fuse its own game put in my hand goes, when it is still there (the floppy crate's reap).
void Reap(const Claim& c) {
    void* player = coop::players::Registry::Get().Local();
    ue_wrap::engine::MainPlayerGrabState gs{};
    if (player && ue_wrap::engine::ReadMainPlayerGrabState(player, gs)) {
        void* held = gs.grabbingActor ? gs.grabbingActor : gs.holdingActor;
        if (held && FK::IsPulledFuse(held)) {
            coop::prop_lifecycle::DestroyLocalProp(held, /*deferred*/true);
            ++g_reaped;
            UE_LOGW("fuse_tower: my pull of tower %d's fuse %u was refused -- the fuse it handed me is reaped",
                    c.tower, c.slot);
            return;
        }
    }
    UE_LOGW("fuse_tower: my pull of tower %d's fuse %u was refused -- its fuse has left my hand, nothing reaped",
            c.tower, c.slot);
}

bool ClientGatesOpen(const sg::Call& call) {
    return !IsClient(Connected()) || RedOpen() || coop::fuse_tower_rows::Applying() || !call.object ||
           !coop::net_pump::IsInAnnouncedWorld(call.object);
}

// ---- the watches ---------------------------------------------------------------------------------------------

// A client's own roll and its lever's judgement never run: the host's world rolls and judges every tower, and
// its rows run each change here. Every route: the fuckuper's timer, an explosion, a tower that loads broken.
sg::Verdict OnRollPre(const sg::Call&) {
    if (!IsClient(Connected()) || RedOpen()) return sg::Verdict::Run;
    if (++g_rollsRefused == 1)
        UE_LOGI("fuse_tower: this client refuses its towers' own rolls and lever judgements -- the host's towers "
                "are the author");
    return sg::Verdict::Cancel;
}

// A parameter's offset in a watched body, one slot per kind (each kind's body is its own function): a player who
// alternates between the towers never walks the parameter chain again.
struct ParamSlot { void* fn = nullptr; int32_t off = -1; };
ParamSlot g_actionCache[FK::kKinds];
ParamSlot g_holdCache[FK::kKinds];

int32_t ParamOffsetOf(ParamSlot (&cache)[FK::kKinds], void* fn, const wchar_t* name) {
    for (ParamSlot& c : cache)
        if (c.fn == fn) return c.off;
    for (ParamSlot& c : cache)
        if (!c.fn) {
            c = {fn, R::FindParamOffset(fn, name)};
            return c.off;
        }
    return R::FindParamOffset(fn, name);
}

// A client's use: a press of a button, a lever or the retract goes to the host, which runs it; a pull runs here
// and its move is claimed as the use ends.
sg::Verdict OnUsePre(const sg::Call& call) {
    g_pullTower = nullptr;
    if (ClientGatesOpen(call)) return sg::Verdict::Run;
    const int32_t actionOff = ParamOffsetOf(g_actionCache, call.function, L"action");
    if (actionOff < 0 || call.locals[actionOff] != 4) return sg::Verdict::Run;
    FK::Kind kind;
    int32_t id;
    uint8_t op = 0;
    int32_t index = -1;
    if (!FK::Identify(call.object, kind, id)) return sg::Verdict::Run;
    switch (FK::ReadUse(kind, call.object, op, index)) {
    case FK::Look::Send:
        ClientSend(Connected(), op, kind, id, index);
        return sg::Verdict::Cancel;
    case FK::Look::Pull:
        if (ClaimsFull()) return sg::Verdict::Cancel;
        g_pullTower = call.object;
        g_pullSlot = index;
        return sg::Verdict::Run;
    default:
        return sg::Verdict::Run;
    }
}

void OnUsePost(const sg::Call& call) {
    if (!call.object || call.object != g_pullTower) return;
    g_pullTower = nullptr;
    FK::Kind kind;
    int32_t id;
    FK::View st;
    auto* s = Connected();
    if (!IsClient(s) || !FK::Identify(call.object, kind, id) || !FK::ReadView(kind, call.object, st) ||
        g_pullSlot >= st.fuseCount || st.fuses[g_pullSlot] != 0)
        return;
    ClientSend(s, coop::net::kFuseTowerOpPull, kind, id, g_pullSlot);
}

// A client's insert above the two easiest difficulties runs here, and its move is claimed as it ends; on those two
// it keeps the fuse and solves, so it is refused here and sent to the host like a press.
sg::Verdict OnInsertPre(const sg::Call& call) {
    g_insertTower = nullptr;
    if (ClientGatesOpen(call)) return sg::Verdict::Run;
    const int32_t holdOff = ParamOffsetOf(g_holdCache, call.function, L"holdObject");
    if (holdOff < 0) return sg::Verdict::Run;
    void* held = *reinterpret_cast<void* const*>(call.locals + holdOff);
    FK::Kind kind;
    int32_t id;
    FK::View st;
    int32_t slot = -1;
    if (!FK::IsFuse(held) || !FK::Identify(call.object, kind, id) || !FK::ReadView(kind, call.object, st) ||
        !FK::ReadFuseLook(kind, call.object, slot) || slot < 0 || slot >= st.fuseCount || st.fuses[slot] != 0)
        return sg::Verdict::Run;
    if (FK::EasyInsert()) {
        ClientSend(Connected(), coop::net::kFuseTowerOpInsert, kind, id, slot, /*claim*/false);
        return sg::Verdict::Cancel;
    }
    if (ClaimsFull()) return sg::Verdict::Cancel;
    // A fuse from the hold slot is announced to the host before its claim is, though it was picked up and used within
    // one tick: the host judges the claim against the hold it has by then.
    if (coop::hand_item::IsLocalHandViewActor(held))
        coop::hand_item::AnnounceHeldNow(*Connected(), coop::players::Registry::Get().Local(), held);
    g_insertTower = call.object;
    g_insertSlot = slot;
    return sg::Verdict::Run;
}

void OnInsertPost(const sg::Call& call) {
    if (!call.object || call.object != g_insertTower) return;
    g_insertTower = nullptr;
    FK::Kind kind;
    int32_t id;
    FK::View st;
    auto* s = Connected();
    if (!IsClient(s) || !FK::Identify(call.object, kind, id) || !FK::ReadView(kind, call.object, st) ||
        g_insertSlot >= st.fuseCount || st.fuses[g_insertSlot] != 1)
        return;
    ClientSend(s, coop::net::kFuseTowerOpInsert, kind, id, g_insertSlot);
}

// A tower generated its puzzle or its fuses (the radio tower's BeginPlay, a late construction): on a client the
// host's kept row for it applies again, since the generator wrote a fresh one over what the rows had brought.
void OnGenPost(const sg::Call& call) {
    if (!IsClient(Connected()) || RedOpen() || !call.object) return;
    FK::Kind kind;
    int32_t id;
    if (FK::Identify(call.object, kind, id))
        coop::fuse_tower_rows::ReapplyKept(static_cast<uint8_t>(kind), id);
}

// A coordinate tower's panel montage reached a notify: on the "finish" one `isAnim` has cleared and `opened` has
// flipped, so the panel is settled and the host's row is brought to it again (coop/world/fuse_tower_rows).
void OnPanelNotifyPost(const sg::Call& call) {
    if (!IsClient(Connected()) || RedOpen() || !call.object) return;
    static void*   sFn = nullptr;
    static int32_t sNameOff = -1;
    if (call.function != sFn) {
        sFn = call.function;
        sNameOff = R::FindParamOffset(call.function, L"NotifyName");
    }
    if (sNameOff < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(call.locals + sNameOff), L"finish")) return;
    FK::Kind kind;
    int32_t id;
    if (FK::Identify(call.object, kind, id))
        coop::fuse_tower_rows::OnPanelFinished(static_cast<uint8_t>(kind), id, call.object);
}

// Each kind's bodies (coop/world/fuse_tower_kind), under one tag a kind and a role.
struct WatchDef {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
    sg::PostFn post;
};
constexpr int kRoles = 7;
constexpr int kTags[FK::kKinds][kRoles] = {
    { 0x43545352 /*'CTSR'*/, 0x4354464E /*'CTFN'*/, 0x4354414F /*'CTAO'*/, 0x43545555 /*'CTUU'*/,
      0x43544750 /*'CTGP'*/, 0x43544746 /*'CTGF'*/, 0x4354504E /*'CTPN'*/ },
    { 0x52545352 /*'RTSR'*/, 0x5254464E /*'RTFN'*/, 0x5254414F /*'RTAO'*/, 0x52545555 /*'RTUU'*/,
      0x52544750 /*'RTGP'*/, 0x52544746 /*'RTGF'*/, 0x5254504E /*'RTPN'*/ },
};
WatchDef g_watches[FK::kKinds * kRoles];
int  g_watchCount = 0;  // the rows a kind has; the rest of its roles are null
// A client's destroy this host applies; the spend it may be is the host half's (coop/world/fuse_tower_host).
void OnDestroyHeard(int senderSlot, void* actor) { HostOnDestroyHeard(Connected(), senderSlot, actor); }

bool g_registered = false;
bool g_settled = false;

void BuildWatches() {
    g_watchCount = 0;
    for (int k = 0; k < FK::kKinds; ++k) {
        const FK::WatchRows& r = FK::WatchesOf(static_cast<FK::Kind>(k));
        const WatchDef defs[kRoles] = {
            { r.roll,      kTags[k][0], &OnRollPre,   nullptr },
            { r.judge,     kTags[k][1], &OnRollPre,   nullptr },
            { r.use,       kTags[k][2], &OnUsePre,    &OnUsePost },
            { r.insert,    kTags[k][3], &OnInsertPre, &OnInsertPost },
            { r.genPuzzle, kTags[k][4], nullptr,      &OnGenPost },
            { r.genFuses,  kTags[k][5], nullptr,      &OnGenPost },
            { r.panelNotify, kTags[k][6], nullptr,    &OnPanelNotifyPost },
        };
        for (const WatchDef& d : defs)
            if (d.row) g_watches[g_watchCount++] = d;
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_registered) return;
    g_registered = true;
    coop::remote_prop::AddDestroyListener(&OnDestroyHeard);
    BuildWatches();
    for (int i = 0; i < g_watchCount; ++i) {
        const WatchDef& w = g_watches[i];
        if (!sg::WatchName(*w.row, w.tag, w.pre, w.post))
            UE_LOGE("fuse_tower: the script-body gate refused the watch on %ls::%ls -- that act stays each peer's own",
                    w.row->Class(), w.row->Name());
    }
}

void Tick() {
    if (auto* s = Connected(); s && s->role() == coop::net::Role::Host) HostDrainWaiting(s);
    if (g_settled || !g_registered) return;
    sg::ResolvePendingNames();
    int live = 0, settled = 0;
    for (int i = 0; i < g_watchCount; ++i) {
        const WatchDef& w = g_watches[i];
        if (sg::NameWatchLive(*w.row, w.tag)) ++live;
        if (sg::NameWatchSettled(*w.row, w.tag)) ++settled;
    }
    if (live == g_watchCount) {
        g_settled = true;
        UE_LOGI("fuse_tower: the towers' gates are live (the roll, the lever's judgement, a use, an insert, the "
                "radio tower's generators, the coordinate panel's notify)");
    } else if (settled == g_watchCount) {
        g_settled = true;
        UE_LOGE("fuse_tower: %d of %d tower gates are dead -- those acts stay each peer's own", g_watchCount - live,
                g_watchCount);
    }
}

void OnOp(const FuseTowerPayload& p, uint8_t sender) {
    auto* s = Connected();
    if (!s || s->role() != coop::net::Role::Host) return;
    HostOffer(s, p, sender);
}

void OnAcks(uint16_t ack, uint16_t refused) {
    g_lastAck = ack;
    size_t kept = 0;
    for (const Claim& c : g_claims) {
        if (SeqAfter(c.seq, ack)) {
            g_claims[kept++] = c;
            continue;
        }
        if (c.seq == refused) {
            if (c.op == coop::net::kFuseTowerOpPull) Reap(c);
            else UE_LOGW("fuse_tower: my insert into tower %d's slot %u was refused -- the host gives the fuse back",
                         c.tower, c.slot);
        }
    }
    g_claims.resize(kept);
}

void Overlay(coop::net::FuseTowerRow& row) {
    for (const Claim& c : g_claims) {
        if (static_cast<uint8_t>(c.kind) != row.kind || c.tower != row.id || c.slot >= row.fuseCount) continue;
        if (c.op == coop::net::kFuseTowerOpPull) {
            row.fuses[c.slot] = 0;
        } else {
            row.fuses[c.slot] = 1;
        }
    }
}

uint64_t OpsSent() { return g_sent; }
size_t PendingClaims() { return g_claims.size(); }
uint64_t RollsRefused() { return g_rollsRefused; }
uint16_t LastSentSeq() { return g_seq; }
uint16_t LastAck() { return g_lastAck; }
uint64_t Reaped() { return g_reaped; }

void DevSendInsert(uint8_t kind, int32_t tower, int32_t index) {
    if (auto* s = Connected(); IsClient(s) && kind < coop::net::kFuseTowerKinds)
        ClientSend(s, coop::net::kFuseTowerOpInsert, static_cast<FK::Kind>(kind), tower, index);
}

bool RedOpen() {
    static const bool red = [] {
        const std::string v = coop::config::ResolveString(::coop::config_registry::rows::tower_drill);
        return v == "red" || v == "joinred" || v == "radiored" || v == "radiojoinred" || v == "radioresetred" ||
               v == "radiofusered";
    }();
    return red;
}

void OnShortPayload(size_t got) {
    if (g_shortWarned) return;
    g_shortWarned = true;
    UE_LOGW("fuse_tower: a FuseTowerState payload is too short (%zu < %zu) -- dropped; said once a session", got,
            sizeof(FuseTowerPayload));
}

void OnDisconnect() {
    const HostCounts h = HostCountsNow();
    if (g_sent || h.taken || OpsRefused() || g_rollsRefused)
        UE_LOGI("fuse_tower: session end -- ops sent %llu, taken %llu, refused %llu (out of reach %llu), dropped "
                "seqs %llu, refunds %llu, reaped %llu, rolls refused %llu", static_cast<unsigned long long>(g_sent),
                static_cast<unsigned long long>(h.taken), static_cast<unsigned long long>(OpsRefused()),
                static_cast<unsigned long long>(h.outOfReach), static_cast<unsigned long long>(h.staleSeqs),
                static_cast<unsigned long long>(h.refunds), static_cast<unsigned long long>(g_reaped),
                static_cast<unsigned long long>(g_rollsRefused));
    g_shortWarned = false;
    HostSessionEnd();
    g_claims.clear();
    g_seq = g_lastAck = 0;
    g_pullTower = g_insertTower = nullptr;
    g_sent = g_reaped = g_claimsCapped = g_rollsRefused = 0;
}

}  // namespace coop::fuse_tower_ops
