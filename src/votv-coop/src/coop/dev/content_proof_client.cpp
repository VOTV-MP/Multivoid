// coop/dev/content_proof_client.cpp -- the clients of the content drill: they do what the host's commands say and report every named
// event of their own lane to the host, which judges (see content_proof_detail.h). A client says only INVALID.

#include "content_proof_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/teleport_client.h"

#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>

namespace coop::dev::content_proof::detail {
namespace {

bool g_named[kMaxBoards] = {};     // the host named the board's key
bool g_known[kMaxBoards] = {};     // and it resolves here: PKnown was said
bool g_armed[kMaxBoards] = {};     // the pen goes down at the next free of the board's claim
bool g_variantSaid = false;
int g_makeK = -1;                  // CmdPaperNew: the board the pencil's paper becomes, until it is made
int g_madeK = -1;                  // and made, until it can be read: then PNewPaper is said
// CmdFar: where the teleport was aimed, until the body reads there.
constexpr float kLandedCm = 150.f;
bool g_farPending = false;
ue_wrap::FVector g_farAt{};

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
    case CmdPaperInk:
        QueueStep(Op::Ink, e.k, static_cast<int>(e.aux));
        return;
    case CmdPaperClose:
        QueueStep(Op::Up, e.k, 0);
        return;
    case CmdPaperNew:
        g_makeK = e.k;
        return;
    case CmdFar:
        ClientGoFar(s);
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
    if ((e.code >= PKnown && e.code <= PCopyHeld) || e.code == PInked || e.code == PNoInk || e.code == PUnsent) Report(s, e);
}

// The game's own teleport onto the base bed's stand, the spot the death revive and the director's stage put a player at (a
// NavMesh floor clear of the capsule, 770 m of forest from the KPP gate where a fresh game's boards stand). Never a raw
// TeleportTo onto a computed offset.
void ClientGoFar(coop::net::Session&) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me) return Invalid("no local player to move");
    const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(me);
    if (bed.kind != coop::shelter_spot::Kind::Bed)
        return Invalid("no base bed to stand at (the stand chosen was %s): the client cannot be put far from the boards",
                       coop::shelter_spot::KindName(bed.kind));
    g_farAt = ue_wrap::FVector{bed.x, bed.y, bed.z};
    if (!coop::teleport_client::ApplyLocally({bed.x, bed.y, bed.z, 0.f, 0.f, 0.f}))
        return Invalid("the game's teleport to the base bed reported failure");
    g_farPending = true;
    Fact("teleporting to the base bed (%.0f, %.0f, %.0f), far from the boards", static_cast<double>(bed.x),
         static_cast<double>(bed.y), static_cast<double>(bed.z));
}

// The teleport call reports the call, not the landing: the body is read until it stands at the stand (nothing announces it).
void ClientFarTick(coop::net::Session& s) {
    if (!g_farPending) return;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !ue_wrap::engine::TryGetActorLocation(me, at)) return;
    if (std::hypot(at.X - g_farAt.X, at.Y - g_farAt.Y) > kLandedCm) return;
    g_farPending = false;
    Ev moved;
    moved.code = PMoved;
    Report(s, moved);
    Fact("stands at the base bed");
}

// The sheet comes as the host's prop does, which nothing announces to a drill: it is looked for each tick.
void MakeTick(coop::net::Session& s) {
    if (g_makeK >= 0) {
        const int made = PaperMake(g_makeK);
        if (made < 0) return Invalid("the pencil's use on the sheet made no paper");
        if (made > 0) {
            g_madeK = g_makeK;
            g_makeK = -1;
        }
        return;
    }
    if (g_madeK < 0 || !SurfaceOfBoard(g_madeK)) return;
    Ev made;
    made.code = PNewPaper;
    made.k = g_madeK;
    made.key = KeyOfBoard(g_madeK);
    Report(s, made);
    g_madeK = -1;
}

void ClientTick(coop::net::Session& s) {
    ForgeTick(s);
    MakeTick(s);
    ClientFarTick(s);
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
        // A joiner's paper that came with its world holds the picture the host saved: read after its birth draw, as an apply is.
        if (CurrentLeg() == Leg::PaperJoin) {
            Ev read;
            read.code = PApplied;
            read.k = k;
            read.aux = 2;
            ScheduleRead(read);
        }
    }
}

void ClientOnDisconnect() {
    for (int k = 0; k < kMaxBoards; ++k) g_named[k] = g_known[k] = g_armed[k] = false;
    g_variantSaid = false;
    g_farPending = false;
    g_makeK = g_madeK = -1;
}

}  // namespace coop::dev::content_proof::detail
