// coop/world/explosion_request_client.cpp -- the client's half of the explosion request lane: see
// coop/world/explosion_request.h. The dissolved birth of an explosion its own player caused is sent as a request. A
// rocket's or sticky bomb's names its shot, the number the client's fire body gave the ShotReport (coop/shots), and goes
// through the shots outbox, which holds it behind that report; the outbox reports what became of each ask through the
// hooks installed here. Game thread.

#include "coop/world/explosion_request.h"

#include "explosion_request_internal.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/hand_blast_red.h"  // [dev] the request arms' reds
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_echo_suppress.h"
#include "coop/shots/shot_fire_body.h"
#include "coop/shots/shot_outbox.h"
#include "coop/world/explosion_recipe.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/explosion_source.h"

#include <cstdint>

namespace coop::explosion_request {
namespace {

namespace RC = coop::explosion_recipe;
namespace XS = ue_wrap::explosion_source;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
using ue_wrap::FVector;

// The one-shot logs of a session: a projectile of this client's own that exploded with no shot sent, and (per cause) a
// request dropped unsent.
bool g_unmappedLogged = false;
bool g_dropLogged     = false;

// A request that could not leave, never retried: counted every time, said once a session.
void NoteDropped(const char* why) {
    ++detail::MutCounters().clientDropped;
    if (g_dropLogged) return;
    g_dropLogged = true;
    UE_LOGW("[EXPLOSION] a request was dropped unsent: %s", why);
}

// The shots outbox sent a blast ask: the kind's sent count.
void OnAskSent(uint8_t requestKind) {
    if (requestKind < 1 || requestKind > 4) return;
    ++detail::MutCounters().requestsSent[requestKind - 1];
}

// The shots outbox lost a blast ask.
void OnAskDropped(uint8_t, coop::shots::outbox::AskDrop reason) {
    using coop::shots::outbox::AskDrop;
    switch (reason) {
        case AskDrop::NotAnnounced:
            return NoteDropped("the hand lane looked after its shot and did not announce the launcher");
        case AskDrop::Queued:
            return NoteDropped("its shot's report left the outbox");
        case AskDrop::NotSent:
            return NoteDropped("the session took no reliable message");
    }
}

void Send(coop::net::Session& s, const coop::net::ExplosionRequestPayload& p, RC::RequestKind kind) {
    if (!s.SendReliable(coop::net::ReliableKind::ExplosionRequest, &p, sizeof(p)))
        return NoteDropped("the session took no reliable message");
    ++detail::MutCounters().requestsSent[detail::KindSlot(kind)];
    UE_LOGI("[EXPLOSION] request sent kind=%u class=%u shot=%u", static_cast<unsigned>(p.kind),
            static_cast<unsigned>(p.srcClass), p.shotId);
}

}  // namespace

namespace detail {

void InstallClient() {
    coop::shots::outbox::SetHooks(coop::shots::outbox::OutboxHooks{&OnAskSent, &OnAskDropped});
}

void ClearClient() {
    g_unmappedLogged = false;
    g_dropLogged     = false;
}

}  // namespace detail

void OnClientBirth(void* sourceObject, void* /*explosionActor*/) {
    coop::net::Session* s = detail::SessionPtr();
    if (!s || !sourceObject) return;
    if (OnClientAtvBirth(sourceObject)) return;  // an ATV's own explosion has its own kind and its own judge
    const XS::Kind kind = XS::KindOfClass(R::ClassOf(sourceObject));
    coop::net::ExplosionRequestPayload p{};
    p.srcClass = RC::SrcClassOf(kind);
    bool atSource = true;  // the blast's place is the source's; a blast at the sender's body sends none
    RC::RequestKind rk{};  // set by every case that goes on; the wire byte is made from it below
    switch (kind) {
        case XS::Kind::Rocket:
        case XS::Kind::Sticky: {
            // The shot the player's own gun body numbered when it spawned this projectile.
            const uint16_t seq = coop::shots::SeqOf(sourceObject);
            if (seq == 0) {
                // A host's projectile copied to this client is the normal case: its blast is the host's.
                if (coop::prop_echo_suppress::IsMirrorSpawn(sourceObject)) return;
                ++detail::MutCounters().unmappedProjectile;
                if (!g_unmappedLogged) {
                    g_unmappedLogged = true;
                    UE_LOGI("[EXPLOSION] a projectile exploded with no shot sent: its blast is not requested");
                }
                return;
            }
            p.shotId = seq;
            rk = RC::RequestKind::Projectile;
            break;
        }
        case XS::Kind::Grenade:
        case XS::Kind::Pipebomb:
        case XS::Kind::PoopGrenade:
        case XS::Kind::SoapGrenade:
        case XS::Kind::Rifle:
        case XS::Kind::Lemonade:
        case XS::Kind::AntiqueGrenade:
            if (coop::dev::hand_blast_red::Is(coop::dev::hand_blast_red::Red::Ask)) return;  // [dev] red ask
            if (!coop::hand_item::IsLocalHandViewActor(sourceObject)) return;
            rk = RC::RequestKind::Hand;
            break;
        case XS::Kind::Player: {
            if (!coop::players::Registry::Get().IsLocal(sourceObject)) return;
            // The Blueprint zeroes the level after the spawn, so it is read here, at the birth.
            float level = 0.0f;
            if (!ue_wrap::vitals::Read(ue_wrap::vitals::Field::GasolinePilled, &level))
                return NoteDropped("the pill level did not read");
            p.pillLevel = level;
            rk       = RC::RequestKind::Self;
            atSource = false;
            break;
        }
        case XS::Kind::Desk: {
            // The desk blasts at the player who handled the module: a blast at the sender's body, with no pill level.
            // [dev] the desk blast drill's red: the blast is not asked.
            static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::desk_blast_off);
            if (s_off) return;
            rk       = RC::RequestKind::Self;
            atSource = false;
            break;
        }
        case XS::Kind::None:
            return;
    }
    p.kind = static_cast<uint8_t>(rk);
    if (atSource) {
        FVector loc{};
        if (!E::TryGetActorLocation(sourceObject, loc)) return NoteDropped("the source's location did not read");
        p.loc[0] = loc.X;
        p.loc[1] = loc.Y;
        p.loc[2] = loc.Z;
    }
    // A projectile's blast leaves behind its shot's report, so the host has the shot first.
    if (rk == RC::RequestKind::Projectile) return coop::shots::outbox::QueueBlastAsk(p);
    // A held item's ask rests on the hand the host knows: one taken and used within a tick is announced first, ahead of the
    // ask on the one ordered lane (a hold already announced sends nothing).
    if (rk == RC::RequestKind::Hand)
        coop::hand_item::AnnounceHeldNow(*s, coop::players::Registry::Get().Local(), sourceObject);
    Send(*s, p, rk);
}

}  // namespace coop::explosion_request
