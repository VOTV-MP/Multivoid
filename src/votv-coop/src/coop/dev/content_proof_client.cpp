// coop/dev/content_proof_client.cpp -- the clients of the content drill: they do what the host's commands say and report every named
// event of their own lane to the host, which judges (see content_proof_detail.h). A client says only INVALID.

#include "content_proof_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady

namespace coop::dev::content_proof::detail {
namespace {

bool g_named[kMaxBoards] = {};     // the host named the board's key
bool g_known[kMaxBoards] = {};     // and it resolves here: PKnown was said
bool g_armed[kMaxBoards] = {};     // the pen goes down at the next free of the board's claim
bool g_variantSaid = false;

}  // namespace

void ClientCommand(coop::net::Session& s, const Ev& e) {
    switch (e.code) {
    case CmdBoard:
        if (e.k >= 0 && e.k < kMaxBoards) {
            SetKey(e.k, e.key);
            g_named[e.k] = true;
            g_known[e.k] = false;
        }
        return;
    case CmdDown:
        QueueStep(Op::Down, e.k, 0);
        return;
    case CmdUp:
        QueueStep(Op::Up, e.k, 0);
        if (e.aux > 0) QueueStep(Op::Ink, e.k, static_cast<int>(e.aux));
        return;
    case CmdStroke:
        QueueStep(Op::Down, e.k, 0);
        QueueStep(Op::Up, e.k, 0);
        QueueStep(Op::Ink, e.k, static_cast<int>(e.aux));
        return;
    case CmdArmFree:
        if (e.k >= 0 && e.k < kMaxBoards) g_armed[e.k] = true;
        return;
    case CmdForge:
        ClientForge(s, e.k, static_cast<Arm>(e.aux));
        return;
    case CmdEnd:
        StopNow();
        return;
    case CmdLoad:
        Fact("fan-out running on the host: this client may rejoin now");
        return;
    default:
        return;
    }
}

void ClientOwnEvent(coop::net::Session& s, const Ev& e) {
    // The pen of an armed board goes down on the tick after the free is heard: the claims base has then taken the revision the
    // free carries, so a gate that is owed is the gate this pen-down meets.
    if (e.code == PFreed && e.k >= 0 && e.k < kMaxBoards && g_armed[e.k]) {
        g_armed[e.k] = false;
        QueueStep(Op::Down, e.k, 0);
    }
    if (e.code >= PKnown && e.code <= PCopyHeld) Report(s, e);
}

void ClientTick(coop::net::Session& s) {
    ForgeTick(s);
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
        coop::players::Registry::Get().LocalPeerId() == 0xFF)
        return;
    if (!g_variantSaid) {
        g_variantSaid = true;
        Ev v;
        v.code = PVariant;
        v.aux = coop::config::ResolveFlag(::coop::config_registry::rows::claims_ignore_end) ? 1u : 0u;
        Report(s, v);
    }
    for (int k = 0; k < kMaxBoards; ++k) {
        if (!g_named[k] || g_known[k] || !SurfaceOfBoard(k)) continue;
        g_known[k] = true;
        Ev known;
        known.code = PKnown;
        known.k = k;
        Report(s, known);
        Fact("board %d resolves here", k);
    }
}

void ClientOnDisconnect() {
    for (int k = 0; k < kMaxBoards; ++k) g_named[k] = g_known[k] = g_armed[k] = false;
    g_variantSaid = false;
}

}  // namespace coop::dev::content_proof::detail
