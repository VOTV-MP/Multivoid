// coop/player/roster.cpp -- see coop/player/roster.h.

#include "coop/player/roster.h"

#include "coop/net/peer_identity.h"
#include "coop/net/session.h"
#include "coop/session/player_handshake.h"
#include "coop/player/nick_color.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace coop::roster {
namespace {

std::atomic<coop::net::Session*> g_session{nullptr};

std::mutex g_mutex;
Snapshot   g_snap;            // guarded by g_mutex
// The lock-free ROLE answer, which is not the snapshot's display field: `localIsHost` is true out
// of session too, because the board synthesises the row you would occupy once you started one. The
// three consumers of the accessor ask a different question -- am I the host of a live session --
// and a solo player answering yes to that was offered the host administration pane. Session AND host, so the two never
// diverge again.
std::atomic<bool> g_localIsHost{false};
unsigned long long g_lastMs = 0;  // throttle stamp (game thread only)

// The row observer and the sample it compares against; game thread only. The colour is part of
// the sample because it is shown on the row and arrives on its own wire path.
void (*g_rowObserver)(int slot) = nullptr;
bool     g_havePrev = false;
Snapshot g_prev;
uint32_t g_prevColor[coop::players::kMaxPeers] = {};

void SampleColors(uint32_t (&out)[coop::players::kMaxPeers]) {
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot)
        out[slot] = coop::nick_color::PackedForSlot(slot);
}

bool SameRow(const Row& a, const Row& b) {
    return std::strcmp(a.nick, b.nick) == 0 && a.playerNo == b.playerNo && a.isHost == b.isHost &&
           a.isLocal == b.isLocal && a.linkKind == b.linkKind && a.ping == b.ping &&
           a.worldReady == b.worldReady && a.muted == b.muted && a.buildMark == b.buildMark;
}

// Compares `cur` with the previous sample, makes `cur` the sample, and calls the observer for each slot
// that differs. Called after the snapshot is published, outside its lock.
void NotifyRowChanges(const Snapshot& cur) {
    void (*const observer)(int) = g_rowObserver;
    uint32_t color[coop::players::kMaxPeers];
    SampleColors(color);
    // No sample yet (the session's first running sample after one that was not running): this one
    // is the baseline, and nothing differs from nothing.
    if (!g_havePrev) {
        g_prev = cur;
        g_havePrev = true;
        std::memcpy(g_prevColor, color, sizeof(color));
        return;
    }
    const Row* now[coop::players::kMaxPeers] = {};
    const Row* before[coop::players::kMaxPeers] = {};
    for (int i = 0; i < cur.count; ++i) now[cur.rows[i].slot] = &cur.rows[i];
    for (int i = 0; i < g_prev.count; ++i) before[g_prev.rows[i].slot] = &g_prev.rows[i];
    bool changed[coop::players::kMaxPeers] = {};
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        if (!now[slot] && !before[slot]) continue;
        changed[slot] = !now[slot] || !before[slot] || !SameRow(*now[slot], *before[slot]) ||
                        color[slot] != g_prevColor[slot];
    }
    g_prev = cur;
    std::memcpy(g_prevColor, color, sizeof(color));
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot)
        if (changed[slot]) observer(slot);
}

}  // namespace

void SetSession(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
}

void Refresh() {
    // Roster changes are rare; throttle to ~6 Hz so a ~60 Hz tick doesn't churn
    // the mutex / WideCharToMultiByte every iteration.
    const unsigned long long now = ::GetTickCount64();
    if (g_lastMs != 0 && now - g_lastMs < 160) return;
    g_lastMs = now;

    Snapshot snap;  // build locally, publish under the lock at the end
    auto* s = g_session.load(std::memory_order_acquire);
    const bool running = (s != nullptr && s->running());
    snap.inSession = running;

    if (!running) {
        // Not in a session: show just YOU so the board isn't blank (you would be
        // the host once you start one).
        snap.localIsHost = true;
        snap.count = 1;
        snap.rows[0].slot = 0;
        snap.rows[0].isLocal = true;
        snap.rows[0].isHost = true;
        snap.rows[0].connected = true;
        // NAMED EXCEPTION: with no session there is no ledger, so this one row is synthesised from
        // the local request and carries no ID. "One derivation" holds WITHIN a session.
        snap.rows[0].playerNo = kNoPlayerNo;
        // Out of session there is no link to measure and never will be, which is
        // the "n/a" case -- NOT the "--" one, which means a sample has not landed
        // yet and implies it still might.
        snap.rows[0].linkKind = coop::net::LinkKind::Local;
        coop::text::CopyUtf8ToBuffer(snap.rows[0].nick, coop::player_handshake::LocalNickname());
        {
            std::lock_guard<std::mutex> lk(g_mutex);
            g_snap = snap;
        }
        // Publish the lock-free mirror AFTER the snapshot is visible: a reader that
        // observes the new role via acquire then also sees the matching snapshot.
        g_localIsHost.store(snap.inSession && snap.localIsHost, std::memory_order_release);
        // No session, no sample: the next running Refresh starts a baseline.
        g_havePrev = false;
        return;
    }

    const bool isHost = (s->role() == coop::net::Role::Host);
    snap.localIsHost = isHost;
    // The local peer's slot: host is always slot 0; a client uses its assigned
    // LocalPeerId. (kPeerIdUnknown during the brief pre-AssignPeerSlot window ->
    // the local row is simply omitted until the slot resolves.)
    const int localSlot = isHost ? 0 : static_cast<int>(coop::players::Registry::Get().LocalPeerId());

    const std::string localId = isHost ? coop::net::peer_identity::LocalGuid() : std::string();
    int idx = 0;
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        // ONE DERIVATION. Presence comes from the LEDGER, which both peers agree on, instead of
        // from connection state, which a client simply does not have for other clients:
        // IsSlotConnected(2) is false on a client no matter who is in slot 2.
        const coop::roster_ledger::Row& led = coop::roster_ledger::Get(slot);
        if (!led.occupied()) continue;
        const bool rowIsLocal = (slot == localSlot);
        Row& r = snap.rows[idx];
        r.slot = slot;
        r.playerNo = led.playerNo;
        if (isHost) {
            const std::string& id = slot == 0 ? localId : led.guid;
            std::snprintf(r.playerId, sizeof(r.playerId), "%s", id.c_str());
            // The host's own row is in its own world; every other slot is the host's gate.
            r.worldReady = (slot == 0) || s->IsSlotWorldReady(slot);
        }
        r.isLocal = rowIsLocal;
        r.isHost = (slot == 0);
        r.connected = true;  // an occupied row IS the presence fact now
        r.muted = led.mutedOnServer;
        r.buildMark = led.buildMark;
        // ONE DERIVATION for the connection facts too. Both come from the ledger, that is from the
        // HOST's measurement, on BOTH roles, so the same player reads the same on every board.
        // There is deliberately no role branch here: asking "what can I measure about you" makes
        // one column answer transport on some rows and routing on others, side by side. The local
        // row is not special-cased either -- your own ping is a real host-measured number and
        // belongs on your own row. Read through DisplayLink, never the raw row: row 0 (the host)
        // carries Local/-1 because the host has no link to itself, which would render as "n/a" on
        // every client board, so DisplayLink substitutes the host<->client RTT the host already
        // published on the viewer's OWN row. See roster_ledger.h.
        const auto link = coop::roster_ledger::DisplayLink(slot);
        r.ping = link.pingMs;
        r.linkKind = link.kind;
        // The display fallback lives in the ledger (ONE copy); the local row
        // still resolves through LocalNickname because our own name is ours
        // before any row exists.
        coop::text::CopyUtf8ToBuffer(r.nick,
                                     rowIsLocal ? coop::player_handshake::LocalNickname()
                                                : coop::roster_ledger::DisplayName(slot));
        ++idx;
    }
    snap.count = idx;

    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_snap = snap;
    }
    g_localIsHost.store(snap.inSession && snap.localIsHost, std::memory_order_release);
    // After the unlock: an observer's own GetSnapshot would deadlock under it.
    if (g_rowObserver) NotifyRowChanges(snap);
}

void GetSnapshot(Snapshot& out) {
    std::lock_guard<std::mutex> lk(g_mutex);
    out = g_snap;
}

void SetRowObserver(void (*fn)(int slot)) {
    g_rowObserver = fn;
    if (!fn) {
        g_havePrev = false;
        return;
    }
    // The baseline is the snapshot the opener seeds its rows from, copied under the same lock.
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_prev = g_snap;
    }
    SampleColors(g_prevColor);
    g_havePrev = true;
}

bool LocalIsHost() { return g_localIsHost.load(std::memory_order_acquire); }

}  // namespace coop::roster
