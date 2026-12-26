// coop/voice/jam.cpp -- see coop/voice/jam.h.

#include "coop/voice/jam.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/active_events.h"

#include <atomic>
#include <cstdint>

namespace coop::voice::jam {
namespace {

namespace AE = ue_wrap::active_events;

// The listener below is a plain function that is never removed (world_identity.h), so it reaches the session through this.
std::atomic<coop::net::Session*> g_session{nullptr};
bool g_listening = false;       // the world-change listener is registered (once per process)
bool g_startRead = false;       // this session's start-of-hosting read has been taken
uint32_t g_droppedAtStart = 0;  // the session's dropped total when the jam last began
bool g_hostJam = false;         // CLIENT: the host's last word

// Developer reds of the voice engine drill, latched on first use: the host never jams, the console's edge is not registered,
// and no client is told of a jam.
bool JamOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_radio_jam_off); return v; }
bool ConsoleEdgeOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_jam_edge_off); return v; }
bool DropsAll() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_jam_drops_all); return v; }
bool TellOff() { static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::voice_jam_tell_off); return v; }

// HOST: the word to `slot`, or with -1 to every client whose world is up. A client that is not ready yet is told at its
// world-ready (ReplayToSlot).
void Tell(coop::net::Session& s, int slot) {
    if (TellOff()) return;
    coop::net::RadioJamPayload p{};
    p.jammed = s.RadioRelayState().Count() > 0 ? 1 : 0;
    if (slot < 0) s.SendReliable(coop::net::ReliableKind::RadioJam, &p, sizeof(p));
    else s.SendReliableToSlot(slot, coop::net::ReliableKind::RadioJam, &p, sizeof(p));
}

void OnWorldChange() noexcept { OnCountEdge(); }

}  // namespace

void OnCountEdge() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host) return;
    // No gamemode (a world that is travelling) is no event: 0, the game's own start value.
    int32_t n = 0;
    if (!(AE::EnsureResolved() && AE::ReadCount(n)) || n < 0) n = 0;
    if (JamOff()) n = 0;
    const int32_t was = s->RadioRelayState().Count();
    s->RadioRelayState().SetCount(n);
    if (was <= 0 && n > 0) {
        g_droppedAtStart = s->RadioRelayState().Dropped();
        UE_LOGI("voice_jam: the radios are JAMMED (activeEvents %d): the host drops the radio frames it is sent and sends none "
                "(with voice.radio_reach_all off none is on the radio, and none is dropped)", n);
        Tell(*s, -1);
    } else if (was > 0 && n <= 0) {
        UE_LOGI("voice_jam: the radios are clear (activeEvents %d); %u radio frame(s) were dropped in the jam", n,
                s->RadioRelayState().Dropped() - g_droppedAtStart);
        Tell(*s, -1);
    }
}

void OnConsoleEdge() {
    if (!ConsoleEdgeOff()) OnCountEdge();
}

void ReplayToSlot(int slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (s && s->role() == coop::net::Role::Host) Tell(*s, slot);
}

void OnHostWord(bool jammed) {
    if (jammed == g_hostJam) return;
    g_hostJam = jammed;
    UE_LOGI("voice_jam: the host says the radios are %s", jammed ? "JAMMED" : "clear");
}

bool Jammed() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return false;
    return s->role() == coop::net::Role::Host ? s->RadioRelayState().Count() > 0 : g_hostJam;
}

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (!g_listening) g_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    if (g_startRead || !session || !session->running() || session->role() != coop::net::Role::Host) return;
    g_startRead = true;
    session->RadioRelayState().SetDropsAll(DropsAll());
    OnCountEdge();
}

void OnDisconnect() {
    g_session.store(nullptr, std::memory_order_release);
    g_startRead = false;
    g_droppedAtStart = 0;
    g_hostJam = false;
}

}  // namespace coop::voice::jam
