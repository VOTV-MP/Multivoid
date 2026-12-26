// coop/voice/radio_peers.cpp -- see coop/voice/radio_peers.h.

#include "coop/voice/radio_peers.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/slot_state.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/core/log.h"

namespace coop::voice::radio_peers {
namespace {

namespace N = coop::net;

struct Told { bool known = false, on = false, echo = false; };
Told g_told[N::kMaxPeers];
bool g_sent = false;
bool g_drillForbids = false;
N::Session* g_session = nullptr;
void (*g_forbidden)(int slot) = nullptr;

Told Own() {
    // [dev] radio_haunt_drill=pair_red: this player's radio is not told.
    static const bool sSilent = coop::config::ResolveEnum(::coop::config_registry::rows::radio_haunt_drill) == "pair_red";
    return {!sSilent, walkie::SwitchedOn(), !g_drillForbids && !coop::config::ResolveFlag(::coop::config_registry::rows::voice_no_echo)};
}

N::RadioStatePayload Packed(const Told& t) {
    N::RadioStatePayload p{};
    p.on = t.on ? 1 : 0;
    p.echoAllowed = t.echo ? 1 : 0;
    return p;
}

void Take(int slot, const Told& t) {
    const bool forbids = !t.echo && g_told[slot].echo;
    g_told[slot] = t;
    if (forbids && g_forbidden) g_forbidden(slot);
}

}  // namespace

State Of(int slot) {
    State s;
    if (slot < 0 || slot >= N::kMaxPeers) return s;
    const Told t = slot == coop::slot_state::Mine() ? Own() : g_told[slot];
    ue_wrap::FVector at{};
    if (!t.known || !coop::slot_state::PlaceOf(slot, at)) return s;
    s.known = true;
    s.on = t.on;
    s.tower = walkie::TowerWorks();
    const float loss = RadioLossAt(walkie::Field(), at.X, at.Y, at.Z);
    s.loss = loss < 0.f ? 0.f : loss > 1.f ? 1.f : loss;
    return s;
}

bool EchoAllowed(int slot) {
    if (slot < 0 || slot >= N::kMaxPeers) return false;
    return slot == coop::slot_state::Mine() ? Own().echo : g_told[slot].known && g_told[slot].echo;
}

void Tick(N::Session& session) {
    g_session = &session;
    const int me = coop::slot_state::Mine();
    if (me >= N::kMaxPeers) return;
    const Told own = Own();
    Told& was = g_told[me];
    const bool same = was.known == own.known && was.on == own.on && was.echo == own.echo;
    if (!same) Take(me, own);
    if (!session.connected() || !own.known || (g_sent && same)) return;
    const N::RadioStatePayload p = Packed(own);
    g_sent = session.SendReliable(N::ReliableKind::RadioState, &p, sizeof(p));
}

void OnState(const N::RadioStatePayload& p, int slot) {
    if (slot < 0 || slot >= N::kMaxPeers || slot == coop::slot_state::Mine()) return;
    Take(slot, {true, p.on != 0, p.echoAllowed != 0});
    UE_LOGI("radio_peers: slot %d's walkie-talkie is %s", slot, p.on ? "on" : "off");
}

void SendJoin(int slot) {
    N::Session* const s = g_session;
    if (!s || s->role() != N::Role::Host) return;
    for (int i = 0; i < N::kMaxPeers; ++i) {
        if (i == slot || !g_told[i].known) continue;
        const N::RadioStatePayload p = Packed(g_told[i]);
        s->SendReliableToSlot(slot, N::ReliableKind::RadioState, &p, sizeof(p), static_cast<uint8_t>(i));
    }
}

void OnDisconnectSlot(int slot) {
    if (slot < 0 || slot >= N::kMaxPeers) return;
    g_told[slot] = Told{};
    if (g_forbidden) g_forbidden(slot);   // what was kept of them goes with them
}

void OnDisconnect() {
    for (Told& t : g_told) t = Told{};
    g_sent = false;
    g_session = nullptr;
}

void DrillForbid() { g_drillForbids = true; }

void SubscribeForbidden(void (*fn)(int slot)) { g_forbidden = fn; }

}  // namespace coop::voice::radio_peers
