// coop/player/sleep_sync.cpp -- see coop/player/sleep_sync.h.

#include "coop/player/sleep_sync.h"

#include "coop/notice/hint_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/sleep_events_red.h"  // [dev] reds: a death says alive; a leave keeps it
#include "coop/net/latest_wins.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState, DisplayName
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

#include "ue_wrap/actors/sleep.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerRagdollState
#include "ue_wrap/world/world_singleton.h"

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace coop::sleep_sync {
namespace {

namespace SLP = ue_wrap::sleep;
using coop::net::SleepOp;
using coop::net::SleepPeerState;
using coop::net::SleepStatePayload;
using coop::net::WireKey;

std::atomic<coop::net::Session*> g_session{nullptr};

// ---- this peer's own state, as polled -------------------------------------------------------------
SleepPeerState g_localState = SleepPeerState::Awake;
WireKey        g_localBed{};              // the bed's class name while not awake, else empty
bool           g_localSleeping = false;   // isSleep
bool           g_dreamProbSuppressed = false;  // a client holds gamemode.dreamProbability at 0
bool           g_diedInRest = false;      // this player has been dead since its rest began; held until the next rest
void*          g_gmInst = nullptr;        // the gamemode the polled state belongs to

// ---- what is known of every peer ------------------------------------------------------------------
// The host: each slot's state as it applied it (slot 0 the host's own, published). A client: as the host
// relayed it.
SleepPeerState g_state[coop::net::kMaxPeers] = {};
WireKey        g_bed[coop::net::kMaxPeers] = {};
bool           g_alive[coop::net::kMaxPeers] = {};    // what the slot's report said of its player's life
WireKey        g_lastBed[coop::net::kMaxPeers] = {};  // the bed its last rest that was not Awake named
bool           g_hostSleeping = false;    // the host: its isSleep as last published. A client: the host's last flag.
// A client: the state last sent to the host.
SleepPeerState g_sentState = SleepPeerState::Awake;
WireKey        g_sentBed{};

bool IsHost(coop::net::Session* s) { return s->role() == coop::net::Role::Host; }

// The subscribers, registered at install (construct on first use, as roster_ledger's are).
std::vector<PeerRestFn>& PeerRestSubscribers() {
    static std::vector<PeerRestFn> v;
    return v;
}

// Every write of a slot's state goes through here: the table, and the subscribers when the state itself changed (a
// bed that changed under the same state is not an edge). The life is stored first, so a subscriber reads it.
void SetPeerState(int slot, SleepPeerState state, const WireKey& bed, bool alive) {
    const bool edge = g_state[slot] != state;
    g_alive[slot] = alive;
    if (state != SleepPeerState::Awake) g_lastBed[slot] = bed;
    g_state[slot] = state;
    g_bed[slot] = bed;
    if (!edge) return;
    for (PeerRestFn fn : PeerRestSubscribers()) fn(slot, state);
}

// Two beds are the same name: the length and the bytes inside it, whatever sits past them.
bool SameBed(const WireKey& a, const WireKey& b) {
    return a.len == b.len && a.len <= sizeof(a.data) && std::memcmp(a.data, b.data, a.len) == 0;
}

// A bed name is a class name: identifier characters inside `len` and zero past it. WireKey's contract says so
// and nothing on the wire enforces it (coop/items/coingun_arbiter.cpp:145-155 clamps the length and stops at
// the first NUL, where this refuses); a name with a line break would forge a line in every peer's log, and a
// tail byte would pass for a change. True with the first fault found.
bool BedFaulty(const WireKey& k, BedRefusal* why) {
    if (k.len > sizeof(k.data)) { *why = BedRefusal::Length; return true; }
    for (size_t i = 0; i < sizeof(k.data); ++i) {
        const unsigned char c = static_cast<unsigned char>(k.data[i]);
        if (i >= k.len) {
            if (c != 0) { *why = BedRefusal::Tail; return true; }
        } else if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            *why = BedRefusal::Charset;
            return true;
        }
    }
    return false;
}

// One warning per refused field, at most one every five seconds each: a hostile sender cannot fill the log, and
// a flood on one field does not hide another's refusal. The fields are the literals this file passes; a table
// that ran out would share its last row, which no caller here can reach.
void Refuse(const char* field, int senderSlot) {
    struct Said { const char* field; bool said; uint64_t lastMs; };
    static Said table[12] = {};
    const uint64_t now = coop::net::NowMs();
    Said* row = nullptr;
    for (Said& e : table) {
        if (e.field && std::strcmp(e.field, field) == 0) { row = &e; break; }
        if (!e.field) { row = &e; e.field = field; break; }
    }
    if (!row) row = &table[11];
    if (row->said && now - row->lastMs < 5000) return;
    row->said = true;
    row->lastMs = now;
    UE_LOGW("sleep_sync: SleepState refused -- %s (sender slot %d)", field, senderSlot);
}

// The bed refusals, counted per sender and reason for the hostile drill (coop/dev/hostile_drill_world).
struct BedRefusals { uint32_t n[4] = {}; };
coop::roster_ledger::PerSlotState<BedRefusals> g_bedRefused;

void RefuseBed(BedRefusal why, int senderSlot) {
    if (senderSlot > 0 && senderSlot < static_cast<int>(coop::net::kMaxPeers))
        ++g_bedRefused[senderSlot].n[static_cast<int>(why)];
    Refuse("bed", senderSlot);
}

// The mode of the line said for the host's current sleep (0 host, 1 everyone, 2 never); -1 while none is.
int g_saidMode = -1;

// The host's name for the chat line; the ledger owns the fallback when the host's row has no nick.
void PushHostAsleepLine() {
    const std::string name = coop::text::ToUtf8(coop::roster_ledger::DisplayName(0));
    char buf[256];
    // The line says what world.sleep_speedup makes of the host's sleep (coop/player/sleep_rest): the row's session value.
    const std::string mode = coop::config::ResolveEnum(coop::config_registry::rows::world_sleep_speedup);
    g_saidMode = mode == "host" ? 0 : mode == "never" ? 2 : 1;
    const char* const fmt = g_saidMode == 0   ? l10n::T("%1$s is asleep -- the world runs faster")
                            : g_saidMode == 2 ? l10n::T("%1$s is asleep -- sleeping does not speed the world up")
                                              : l10n::T("%1$s is asleep -- the world speeds up once everyone sleeps");
    if (l10n::Fmt(buf, sizeof(buf), fmt, name.c_str()) < 0) return;
    // A status readout of a state that ends: reading it back hours later would be noise, not history.
    coop::hint_feed::Style st;
    st.keep = coop::hint_feed::Keep::Transient;
    coop::hint_feed::Say(std::string(buf), coop::hint_feed::Kind::HostRest, st);
}

// CLIENT: the row's session value changed (the host set it mid-sleep, or its value reached this client after the host's
// flag did) while the host sleeps: the line is said again when the mode it named is no longer the row's.
void OnSpeedupRowChanged() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || IsHost(s) || !g_hostSleeping || g_saidMode < 0) return;
    const std::string mode = coop::config::ResolveEnum(coop::config_registry::rows::world_sleep_speedup);
    const int now = mode == "host" ? 0 : mode == "never" ? 2 : 1;
    if (now != g_saidMode) PushHostAsleepLine();
}

// To one slot, or (toSlot < 0) to every client but `exceptSlot` (-1: none).
void SendPeerRest(coop::net::Session* s, int toSlot, int slot, int exceptSlot = -1) {
    SleepStatePayload p{};
    p.op = static_cast<uint8_t>(SleepOp::PeerRest);
    p.state = static_cast<uint8_t>(g_state[slot]);
    p.slot = static_cast<uint8_t>(slot);
    p.bed = g_bed[slot];
    if (toSlot >= 0) {
        s->SendReliableToSlot(toSlot, coop::net::ReliableKind::SleepState, &p, sizeof(p));
        return;
    }
    for (int to = 1; to < static_cast<int>(coop::net::kMaxPeers); ++to)
        if (to != exceptSlot) s->SendReliableToSlot(to, coop::net::ReliableKind::SleepState, &p, sizeof(p));
}

void SendHostAsleep(coop::net::Session* s, int toSlot) {
    SleepStatePayload p{};
    p.op = static_cast<uint8_t>(SleepOp::HostAsleep);
    p.state = g_hostSleeping ? 1 : 0;
    if (toSlot < 0) s->SendReliable(coop::net::ReliableKind::SleepState, &p, sizeof(p));
    else s->SendReliableToSlot(toSlot, coop::net::ReliableKind::SleepState, &p, sizeof(p));
}

// ---- the host's side of a client's reports --------------------------------------------------------
// The host's applications of a client's rest report, per sender (an instrument: the world_latest drill counts
// them).
coop::roster_ledger::PerSlotState<uint32_t> g_reportsApplied;

// A client's rest reports, the newest kept at a pace (coop/net/latest_wins.h). The state on the wire is a level,
// sent on its edge; a player's entries and exits peak at 1 a second and 3 in ten in the archived client logs, and
// a changed state is relayed to every client, so a sender past its burst costs every peer a message. A state still
// owed when the player leaves is dropped with the slot; one still owed otherwise is paid like any other: only a
// sender past its burst is ever owed, and it could send the same state again. MTA applies a client's element data
// at once (CGame.cpp:2757); paced here for the relay's cost.
constexpr coop::net::IntentBudget kRestBudget{4.0f, 1.0f};
struct PendingRest {
    SleepPeerState state = SleepPeerState::Awake;
    WireKey bed{};
    bool alive = false;
    coop::net::LatestWins pace;
};
coop::roster_ledger::PerSlotState<PendingRest> g_pending;

bool HoldsRest(int slot, SleepPeerState state, const WireKey& bed, bool alive) {
    return g_state[slot] == state && g_alive[slot] == alive && SameBed(g_bed[slot], bed);
}

// HOST: a client's changed rest state, stored and relayed to every client but the reporter, as MTA's element-data
// relay skips its source (CGame.cpp:2761, the skip at :2768). MTA relays to joined players only; ours is the same
// through SendReliableToSlot's pre-world gate (coop/net/session.cpp:99).
void ApplyRest(coop::net::Session* s, int slot, SleepPeerState state, const WireKey& bed, bool alive) {
    SetPeerState(slot, state, bed, alive);
    ++g_reportsApplied[slot];
    SendPeerRest(s, -1, slot, slot);
    UE_LOGI("sleep_sync: slot %d is now %d (bed '%.*s', alive %d)", slot, static_cast<int>(state),
            static_cast<int>(bed.len), bed.data, alive ? 1 : 0);
}

// ---- this peer's own state ------------------------------------------------------------------------
// The state of the gamemode now: dreaming over resting over awake. False while the flags do not resolve.
bool ReadLocal(SleepPeerState* state, bool* sleeping) {
    float asleep = 0.f, dreaming = 0.f;
    namespace V = ue_wrap::vitals;
    if (!V::Read(V::Field::Sleeping, &asleep) || !V::Read(V::Field::Dreaming, &dreaming)) return false;
    *sleeping = asleep != 0.f;
    *state = dreaming != 0.f ? SleepPeerState::Dreaming
                             : (*sleeping ? SleepPeerState::Resting : SleepPeerState::Awake);
    return true;
}

// A CLIENT: this peer's polled state to the host. Recorded as sent only when the transport took it.
void SendClientRest(coop::net::Session* s) {
    SleepStatePayload p{};
    p.op = static_cast<uint8_t>(SleepOp::ClientRest);
    p.state = static_cast<uint8_t>(g_localState);
    p.alive = g_diedInRest && !coop::dev::sleep_events_red::Is(coop::dev::sleep_events_red::Red::LifeOff) ? 0 : 1;
    p.bed = g_localBed;
    if (s->SendReliableToSlot(0, coop::net::ReliableKind::SleepState, &p, sizeof(p))) {
        g_sentState = g_localState;
        g_sentBed = g_localBed;
    }
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::config::Subscribe(coop::config_registry::rows::world_sleep_speedup, &OnSpeedupRowChanged);
}

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (!SLP::EnsureResolved()) return;
    void* gm = ue_wrap::world_singleton::Gamemode();
    if (!gm) return;

    // A fresh gamemode (boot, level reload) starts awake with its own dreamProbability; what was
    // published stays until the poll below compares it with the new one.
    if (gm != g_gmInst) {
        g_gmInst = gm;
        g_localState = SleepPeerState::Awake;
        std::memset(&g_localBed, 0, sizeof(g_localBed));
        g_localSleeping = false;
        g_dreamProbSuppressed = false;
        g_diedInRest = false;
    }

    SleepPeerState state = SleepPeerState::Awake;
    bool sleeping = false;
    if (!ReadLocal(&state, &sleeping)) return;
    // Has this player been dead since its rest began? A death ends the rest through the game's wakeup(), which reads
    // as a wake; one killed while fainted gets no wakeup() and reads Awake only after the revive. So the flag is latched
    // while the rest lasts and until the next one. Read only while a rest lasts or ends.
    if (state != SleepPeerState::Awake && g_localState == SleepPeerState::Awake) g_diedInRest = false;
    if (state != SleepPeerState::Awake || g_localState != SleepPeerState::Awake) {
        bool ragdoll = false, dead = false;
        void* const me = coop::players::Registry::Get().Local();
        if (me && ue_wrap::engine::ReadMainPlayerRagdollState(me, ragdoll, dead) && dead) g_diedInRest = true;
    }
    if (state != g_localState || sleeping != g_localSleeping) {
        // The bed is read at the edge only: the gamemode sets it before isSleep rises, and a read per tick
        // would allocate. Into a dream the bed is kept as published: the non-ariral wakeup() clears
        // gamemode.bed before the dream, so a read there finds none.
        WireKey bed{};
        if (state == SleepPeerState::Dreaming && g_localState != SleepPeerState::Awake) bed = g_localBed;
        else if (state != SleepPeerState::Awake) coop::net::WireKeyFromString(SLP::BedClassName(), bed);
        g_localState = state;
        g_localSleeping = sleeping;
        g_localBed = bed;
        UE_LOGI("sleep_sync: local state %d (sleeping %d, bed '%.*s')", static_cast<int>(state),
                sleeping ? 1 : 0, static_cast<int>(bed.len), bed.data);
    }

    if (IsHost(s)) {
        // The host's own state is published to every client on a change; while nobody is connected the
        // tables still follow it, and a joiner is sent them (QueueConnectBroadcastForSlot).
        if (sleeping != g_hostSleeping) {
            g_hostSleeping = sleeping;
            if (s->connected()) SendHostAsleep(s, -1);
        }
        if (!HoldsRest(0, g_localState, g_localBed, !g_diedInRest)) {
            SetPeerState(0, g_localState, g_localBed, !g_diedInRest);
            if (s->connected()) SendPeerRest(s, -1, 0);
        }
        return;
    }

    if (!s->connected()) return;

    // A client holds the game's own roll off for the session: its Delay(500) counts world time held at 1, so it would
    // fire a second roll 500 real seconds into a long rest, after coop/player/nightmare_roll's one roll at 25.
    if (!g_dreamProbSuppressed && SLP::SetDreamProbability(0.f)) g_dreamProbSuppressed = true;

    if (g_localState != g_sentState || !SameBed(g_localBed, g_sentBed)) SendClientRest(s);
}

void OnReliable(const uint8_t* payload, size_t len, uint8_t senderSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (len != sizeof(SleepStatePayload)) return Refuse("length", senderSlot);
    SleepStatePayload p{};
    std::memcpy(&p, payload, sizeof(p));
    if (p.op > static_cast<uint8_t>(SleepOp::PeerRest)) return Refuse("op", senderSlot);
    if (p.state > static_cast<uint8_t>(p.op == static_cast<uint8_t>(SleepOp::HostAsleep)
                                           ? SleepPeerState::Resting
                                           : SleepPeerState::Dreaming))
        return Refuse("state", senderSlot);
    if (p.alive > 1) return Refuse("alive", senderSlot);
    BedRefusal fault{};
    if (BedFaulty(p.bed, &fault)) return RefuseBed(fault, senderSlot);
    if (p.op == static_cast<uint8_t>(SleepOp::HostAsleep)) {
        if (p.slot != 0) return Refuse("slot", senderSlot);
        if (p.bed.len != 0) return Refuse("bed", senderSlot);
    }

    if (IsHost(s)) {
        // The host takes a client's own state only, from the transport's sender slot.
        if (p.op != static_cast<uint8_t>(SleepOp::ClientRest)) return Refuse("op for the host", senderSlot);
        if (senderSlot == 0 || senderSlot >= coop::net::kMaxPeers) return Refuse("sender", senderSlot);
        if (p.slot != 0) return Refuse("slot", senderSlot);
        // MTA acts on a joined player's reports only (CGame.cpp:2376; coop/interactables/dish_calib_sync.cpp).
        if (!s->IsSlotWorldReady(senderSlot)) return Refuse("slot", senderSlot);
        const SleepPeerState state = static_cast<SleepPeerState>(p.state);
        if (state == SleepPeerState::Awake && p.bed.len != 0) return RefuseBed(BedRefusal::AwakeWithBed, senderSlot);
        const bool alive = p.alive != 0;
        PendingRest& pend = g_pending[senderSlot];
        if (HoldsRest(senderSlot, state, p.bed, alive)) {
            pend.pace.Withdraw();
            return;
        }
        pend.state = state;
        pend.bed = p.bed;
        pend.alive = alive;
        if (pend.pace.Offer(kRestBudget, coop::net::NowMs())) ApplyRest(s, senderSlot, state, p.bed, alive);
        return;
    }

    // A client takes the host's word only (the transport's slot 0).
    if (senderSlot != 0) return Refuse("sender", senderSlot);
    switch (static_cast<SleepOp>(p.op)) {
    case SleepOp::HostAsleep: {
        const bool now = p.state != 0;
        if (now && !g_hostSleeping) PushHostAsleepLine();
        if (now != g_hostSleeping) UE_LOGI("sleep_sync: the host is %s", now ? "asleep" : "awake");
        g_hostSleeping = now;
        if (!now) g_saidMode = -1;
        // The host refuses a rest from a slot it does not yet hold world-ready, so a rest sent early is sent
        // again here (the connect broadcast reaches this slot only once it is); a held one is dropped there.
        if (g_localState != SleepPeerState::Awake) SendClientRest(s);
        break;
    }
    case SleepOp::PeerRest: {
        if (p.slot >= coop::net::kMaxPeers) return Refuse("slot", senderSlot);
        const SleepPeerState state = static_cast<SleepPeerState>(p.state);
        if (!HoldsRest(p.slot, state, p.bed, p.alive != 0)) {
            SetPeerState(p.slot, state, p.bed, p.alive != 0);
            UE_LOGI("sleep_sync: peer %u is now %d (bed '%.*s')", static_cast<unsigned>(p.slot),
                    static_cast<int>(state), static_cast<int>(p.bed.len), p.bed.data);
        }
        break;
    }
    default:
        Refuse("op for a client", senderSlot);
        break;
    }
}

void QueueConnectBroadcastForSlot(int peerSlot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !IsHost(s)) return;
    if (peerSlot <= 0 || peerSlot >= static_cast<int>(coop::net::kMaxPeers)) return;
    SendHostAsleep(s, peerSlot);
    for (int slot = 0; slot < static_cast<int>(coop::net::kMaxPeers); ++slot)
        if (g_state[slot] != SleepPeerState::Awake) SendPeerRest(s, peerSlot, slot);
}

void OnDisconnectForSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !IsHost(s)) return;
    if (slot <= 0 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    g_pending[slot].pace.Withdraw();
    // A leave is no wake.
    const bool alive = coop::dev::sleep_events_red::Is(coop::dev::sleep_events_red::Red::LeaveOff) && g_alive[slot];
    g_alive[slot] = alive;
    g_lastBed[slot] = WireKey{};
    if (g_state[slot] == SleepPeerState::Awake) return;  // every client already holds it awake
    SetPeerState(slot, SleepPeerState::Awake, WireKey{}, alive);
    SendPeerRest(s, -1, slot);
}

std::wstring PeerLastBed(int slot) {
    if (slot < 0 || slot >= static_cast<int>(coop::net::kMaxPeers)) return std::wstring();
    return coop::net::StringFromWireKey(g_lastBed[slot]);
}

bool PeerAlive(int slot) {
    return slot >= 0 && slot < static_cast<int>(coop::net::kMaxPeers) && g_alive[slot];
}

void SubscribePeerRest(PeerRestFn fn) {
    if (!fn) return;
    for (PeerRestFn existing : PeerRestSubscribers())
        if (existing == fn) return;  // a per-session install runs again: once per function
    PeerRestSubscribers().push_back(fn);
}

SleepPeerState PeerState(int slot) {
    return (slot >= 0 && slot < static_cast<int>(coop::net::kMaxPeers)) ? g_state[slot]
                                                                         : SleepPeerState::Awake;
}

bool HostAsleepNow() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && !IsHost(s)) return g_hostSleeping;
    return SLP::IsSleeping();
}

void PayOwed(coop::net::Session& session) {
    if (session.role() != coop::net::Role::Host) return;
    uint64_t now = 0;  // read once, and only when a report is owed
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot) {
        PendingRest& pend = g_pending[slot];
        if (!pend.pace.Owed()) continue;
        if (HoldsRest(slot, pend.state, pend.bed, pend.alive)) {  // the slot's own arrival or leaving got there first
            pend.pace.Withdraw();
            continue;
        }
        if (now == 0) now = coop::net::NowMs();
        if (pend.pace.Due(kRestBudget, now)) ApplyRest(&session, slot, pend.state, pend.bed, pend.alive);
    }
}

uint32_t ReportsApplied(int slot) { return g_reportsApplied[slot]; }

uint32_t BedRefusalsFrom(int slot, BedRefusal why) {
    return g_bedRefused[slot].n[static_cast<int>(why)];
}

bool LocalInBed() { return g_localState != SleepPeerState::Awake; }

void OnDisconnect() {
    // Restore the SP nightmare sentinel. A host still asleep keeps sleeping: its timelapse was the game's own
    // all along. A client that loses its session leaves to the menu; its world stays at 1, which is what it ran.
    if (g_dreamProbSuppressed) {
        SLP::SetDreamProbability(-1.f);
        g_dreamProbSuppressed = false;
    }
    g_localState = SleepPeerState::Awake;
    std::memset(&g_localBed, 0, sizeof(g_localBed));
    g_localSleeping = false;
    g_gmInst = nullptr;
    g_diedInRest = false;
    for (auto& st : g_state) st = SleepPeerState::Awake;
    std::memset(g_bed, 0, sizeof(g_bed));
    for (bool& a : g_alive) a = false;
    std::memset(g_lastBed, 0, sizeof(g_lastBed));
    g_hostSleeping = false;
    g_saidMode = -1;
    g_sentState = SleepPeerState::Awake;
    std::memset(&g_sentBed, 0, sizeof(g_sentBed));
}

}  // namespace coop::sleep_sync
