// coop/dispatch/event_dispatch_intent.cpp -- the CLIENT->HOST INTENT / REQUEST reliable-kind case
// bodies: a client asks the HOST to perform an action it alone is authoritative for. The switch
// below is the family's membership declaration; nothing re-lists it.
//
// The intent family is a distinct concept from keyed device-STATE mirrors. MOST cases are
// CLIENT->HOST and gate on role()==Host plus a client sender slot (1..kMaxPeers-1) at the
// trust boundary before handing the request to the authoritative module -- but not all of
// them, so read the case: GrabRefused, RemoverResult and PropActReply are HOST->CLIENT answers and RoachConsumed
// defers both gates to roach_sync::OnConsumedIntent. Family contract per coop/dispatch/event_dispatch.h:
// returns true iff msg.kind is in this family. The economy kinds (orders, coin gun, upgrades, point
// sacks) live in event_dispatch_economy.cpp, the presses on the station's fixed devices in
// event_dispatch_device_intent.cpp.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/player/hit_intent.h"  // CLIENT->HOST a swing that hit a creature's mirror
#include "coop/creatures/erie_carry.h"  // CLIENT->HOST let-go or throw of a carried Erie
#include "coop/creatures/kerfur_convert_host.h"
#include "coop/creatures/roach_sync.h"    // CLIENT->HOST local roach consumption intent
#include "coop/interactables/atv_authority.h"  // CLIENT->HOST an ATV seat or takeover request, judged by the host
#include "coop/interactables/atv_passenger_judge.h"  // the same for a passenger seat
#include "coop/interactables/atv_seat_table.h"  // kPassengerSeats
#include "coop/interactables/sleepingbag_sync.h"  // CLIENT->HOST fold/unfold; HOST runs the source Blueprint
#include "coop/creatures/kerfus_intent.h"  // CLIENT->HOST a Kerfus verb (on/off, fix the servers, pat)
#include "coop/element/element.h"  // kInvalidId
#include "coop/props/pack_trash_intent.h"  // CLIENT->HOST bagging of a pile or clump
#include "coop/props/prop_act_host.h"  // CLIENT->HOST a take or use of a shared prop, and its commit
#include "coop/props/prop_act_request.h"  // HOST->CLIENT its answer
#include "coop/props/prop_drop_intent.h"  // CLIENT->HOST client-placed keyed prop
#include "coop/props/prop_tool_flags.h"  // CLIENT->HOST a press of the prop-properties tool; HOST->CLIENT its answer
#include "coop/props/remover_request.h"  // CLIENT->HOST the tool gun's remover; HOST->CLIENT its answer
#include "coop/items/broom_stroke.h"
#include "coop/comms/ping.h"  // CLIENT->HOST mark a spot; HOST->CLIENTS the mark
#include "coop/world/rod_strike.h"  // CLIENT->HOST the line a guest used its lightning rod along
#include "coop/world/arir_rep_sync.h"  // CLIENT->HOST a swing beside the following Ariral
#include "coop/world/explosion_request.h"  // CLIENT->HOST a shot and an explosion request, strictly checked and queued
#include "coop/props/prop_act_fire_ask.h"  // CLIENT->HOST a light on a salt rocket, judged and performed on the host
#include "coop/props/trash_channel.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"  // ue_wrap::FVector (ThrowIntent camFwd)

#include <cmath>
#include <cstring>
#include <string>

namespace coop::event_feed {

bool HandleIntentEvent(net::Session& session,
                       const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::SleepingbagIntent: {
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: SleepingbagIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: SleepingbagIntent from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen != sizeof(net::SleepingbagIntentPayload)) {
            UE_LOGW("event_feed: SleepingbagIntent payload size %zu != %zu",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::SleepingbagIntentPayload));
            break;
        }
        net::SleepingbagIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::sleepingbag_sync::OnIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::KerfurConvertRequest: {
        // client->host kerfur on/off conversion request. Host-authoritative (the client asks and
        // the host runs the verb); the handler validates the element + class + the BP kill-guard, runs the real
        // verb, and converges the BP-internal spawn/destroy side effects onto the wire
        // (coop::kerfur_convert).
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: KerfurConvertRequest received on a client -- dropping");
            break;
        }
        const uint8_t senderSlot =
            (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                ? static_cast<uint8_t>(msg.senderPeerSlot)
                : static_cast<uint8_t>(0xFF);
        // Both refusals are the lane's to say, in its tally: a sender cannot make the router's log the cost.
        if (msg.payloadLen < sizeof(net::KerfurConvertPayload)) {
            coop::kerfur_convert_host::NoteRefused(senderSlot, "payload too short");
            break;
        }
        net::KerfurConvertPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.toProp != 0 && p.toProp != 1) {
            coop::kerfur_convert_host::NoteRefused(senderSlot, "toProp out of range");
            break;
        }
        coop::kerfur_convert_host::OnConvertRequest(p, senderSlot);
        break;
    }
    case net::ReliableKind::GrabRefused: {
        // HOST->CLIENT, one recipient, never relayed: the answer to a GrabIntent the host did not
        // perform, or (reason HoldEnded) the notice that the host ended the recipient's carry.
        // coop::trash_channel::OnGrabRefused.
        if (msg.payloadLen < sizeof(net::GrabRefusedPayload)) {
            UE_LOGW("event_feed: GrabRefused payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::GrabRefusedPayload));
            break;
        }
        net::GrabRefusedPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::trash_channel::OnGrabRefused(p.eid, p.reason, p.reqId);
        break;
    }
    case net::ReliableKind::GrabIntent: {
        // CLIENT->HOST chipPile grab REQUEST. Host-authoritative (the client asks and the host runs
        // the verb).
        // The host validates the eid is a tracked PILED pile and that the sender is not already
        // holding one, executes playerGrabbed on puppet-N, and broadcasts the authoritative
        // PropConvert{kToClump}. coop::trash_channel::OnGrabIntent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: GrabIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: GrabIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::GrabIntentPayload)) {
            UE_LOGW("event_feed: GrabIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::GrabIntentPayload));
            break;
        }
        net::GrabIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.eid == 0) {
            UE_LOGW("event_feed: GrabIntent eid==0 -- dropping");
            break;
        }
        UE_LOGI("[GRAB-INTENT] RECEIVED eid=%u slot=%d", p.eid, msg.senderPeerSlot);
        coop::trash_channel::OnGrabIntent(session, p.eid, p.reqId, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::PackTrashIntent: {
        // CLIENT->HOST bagging REQUEST: the pile or clump a client used a folded bag or a roll on.
        // The host re-tests the target through the sender's own reach token, then spawns the bag
        // and destroys the target itself, so the prop seams carry both. The reach, the type and the
        // rate live in the module; the format lives here.
        // coop::pack_trash_intent::OnPackTrashIntent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: PackTrashIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: PackTrashIntent from invalid senderPeerSlot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::PackTrashIntentPayload)) {
            UE_LOGW("event_feed: PackTrashIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PackTrashIntentPayload));
            break;
        }
        net::PackTrashIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.eid == 0) {
            UE_LOGW("event_feed: PackTrashIntent eid==0 -- dropping");
            break;
        }
        if (p.targetKind > 1 || p.toolKind > 1) {
            UE_LOGW("event_feed: PackTrashIntent kinds out of range (target=%u tool=%u) -- dropping",
                    static_cast<unsigned>(p.targetKind), static_cast<unsigned>(p.toolKind));
            break;
        }
        UE_LOGI("[PACK-TRASH] RECEIVED eid=%u slot=%d target=%u tool=%u", p.eid, msg.senderPeerSlot,
                static_cast<unsigned>(p.targetKind), static_cast<unsigned>(p.toolKind));
        coop::pack_trash_intent::OnPackTrashIntent(session, p,
                                                   static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::RemoverRequest: {
        // CLIENT->HOST: a client pressed the tool gun's remover. The host judges the sender's right, the element, who
        // holds it and whether the sender could see it, and removes the prop itself (coop::remover_request). Never
        // relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: RemoverRequest received on a client -- dropping");
            break;
        }
        const uint8_t senderSlot =
            (msg.senderPeerSlot >= 0 && msg.senderPeerSlot < net::kMaxPeers)
                ? static_cast<uint8_t>(msg.senderPeerSlot)
                : static_cast<uint8_t>(0xFF);
        // The refusal is the lane's to say, in its tally: a sender cannot make the router's log the cost.
        if (msg.payloadLen < sizeof(net::RemoverRequestPayload)) {
            coop::remover_request::NoteRefused(senderSlot, "payload too short");
            break;
        }
        net::RemoverRequestPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::remover_request::OnRequest(p, senderSlot);
        break;
    }
    case net::ReliableKind::RemoverResult: {
        // HOST->CLIENT: what the host did with this client's RemoverRequest (coop::remover_request shows the five
        // visible reasons).
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 ||
            msg.payloadLen < sizeof(net::RemoverResultPayload)) {
            UE_LOGW("event_feed: RemoverResult dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::RemoverResultPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::remover_request::OnResult(p);
        break;
    }
    case net::ReliableKind::PropPropsIntent:
        // CLIENT->HOST: a client pressed the toolgun's prop-properties tool; the lane checks the role and the format,
        // judges the press and runs the tool's values on the host's copy. Never relayed.
        coop::prop_tool_flags::OnIntentReceived(msg.senderPeerSlot, msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::PropPropsState:
        // HOST->CLIENT: a prop's flags as the host holds them, or why it refused this client's press.
        coop::prop_tool_flags::OnStateReceived(msg.senderPeerSlot, msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::HitIntent: {
        // CLIENT->HOST: a client's swing hit a host entity's mirror. The host judges the swing and runs the verb on its
        // own copy (coop::hit_intent); the format lives here. Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: HitIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: HitIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::HitIntentPayload)) {
            UE_LOGW("event_feed: HitIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::HitIntentPayload));
            break;
        }
        net::HitIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // The trust boundary: a known verb, a named target, a damage that is not negative, and every float a
        // finite value within the world's range.
        constexpr float kMaxComponent = 1e7f;
        const auto bounded = [](float v) { return std::isfinite(v) && std::fabs(v) <= kMaxComponent; };
        bool floatsOk = bounded(p.damage) && p.damage >= 0.f;
        for (int i = 0; i < 3; ++i) floatsOk = floatsOk && bounded(p.hitLoc[i]) && bounded(p.impact[i]);
        if (p.verb >= net::kHitVerbCount || !floatsOk ||
            p.targetEid == coop::element::kInvalidId) {
            UE_LOGW("event_feed: HitIntent verb=%u eid=%u out of range -- dropping",
                    static_cast<unsigned>(p.verb), p.targetEid);
            break;
        }
        coop::hit_intent::OnIntent(static_cast<int>(msg.senderPeerSlot), p);
        break;
    }
    case net::ReliableKind::ExplosionRequest: {
        // CLIENT->HOST: an explosion this client's player caused was dissolved here. The host judges it and
        // performs it natively (coop::explosion_request); the format lives there, counted. Never relayed. The handler
        // refuses a sender that is not world-ready, as MTA tests IsJoined
        // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2835).
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: ExplosionRequest received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: ExplosionRequest from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        coop::explosion_request::OnRequestReceived(static_cast<int>(msg.senderPeerSlot), msg.payload, msg.payloadLen);
        break;
    }
    case net::ReliableKind::RodStrikeAsk: {
        // CLIENT->HOST: the line this client used its lightning rod along. Never relayed; coop/world/rod_strike judges it.
        net::RodStrikeAskPayload p{};
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: RodStrikeAsk dropped (role, slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::rod_strike::OnAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::AriralSwingAsk: {
        // CLIENT->HOST: this client's player swung beside an Ariral. Never relayed; coop/world/arir_rep_sync judges it.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != 0) {
            UE_LOGW("event_feed: AriralSwingAsk dropped (role, slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        coop::arir_rep_sync::OnSwingAsk(msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::AtvExplodeRequest: {
        // CLIENT->HOST: the ATV this client syncs exploded here and its blast was dissolved. The host judges the
        // sender is the ATV's syncer and performs the blast (coop::explosion_request); the format lives there,
        // counted. Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: AtvExplodeRequest received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: AtvExplodeRequest from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        coop::explosion_request::OnAtvRequestReceived(static_cast<int>(msg.senderPeerSlot), msg.payload,
                                                      msg.payloadLen);
        break;
    }
    case net::ReliableKind::PropIgniteIntent: {
        // CLIENT->HOST: this client's player lit a prop its own copy refused to run. The host judges the light
        // and performs it on its own copy (coop::prop_act_fire_ask); the format lives there, counted. Never relayed.
        // The handler refuses a sender that is not world-ready, as MTA tests IsJoined
        // (reference/mtasa-blue/Server/mods/deathmatch/logic/CGame.cpp:2835).
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: PropIgniteIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: PropIgniteIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        coop::prop_act_fire_ask::OnIntentReceived(static_cast<int>(msg.senderPeerSlot), msg.payload, msg.payloadLen);
        break;
    }
    case net::ReliableKind::AtvSeat: {
        // CLIENT->HOST: this client's player sat in an ATV's driver seat or left it, or asks for one of its passenger
        // seats or leaves it (seat 1..3). The host judges the request and answers it (coop::atv_authority::OnSeat,
        // coop::atv_passenger_judge::OnSeat). Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: AtvSeat received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: AtvSeat from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::AtvSeatPayload)) {
            UE_LOGW("event_feed: AtvSeat payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::AtvSeatPayload));
            break;
        }
        net::AtvSeatPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        const uint8_t sender = static_cast<uint8_t>(msg.senderPeerSlot);
        if (p.seat >= 1 && p.seat <= coop::atv_seat_table::kPassengerSeats) coop::atv_passenger_judge::OnSeat(p, sender);
        else coop::atv_authority::OnSeat(p, sender);
        break;
    }
    case net::ReliableKind::AtvTakeover: {
        // CLIENT->HOST: this client's player took hold of an ATV with the grav hand. The host judges the
        // request and answers it (coop::atv_authority::OnTakeover). Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: AtvTakeover received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: AtvTakeover from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::AtvTakeoverPayload)) {
            UE_LOGW("event_feed: AtvTakeover payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::AtvTakeoverPayload));
            break;
        }
        net::AtvTakeoverPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::atv_authority::OnTakeover(p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::PropActRequest: {
        // CLIENT->HOST: a client asks to take or use a shared prop before its verb runs. The host judges it, and
        // answers a grant or a refusal (coop::prop_act_host). Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: PropActRequest received on a client -- dropping");
            break;
        }
        const uint8_t senderSlot = (msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers)
                                       ? static_cast<uint8_t>(msg.senderPeerSlot)
                                       : static_cast<uint8_t>(0xFF);
        // The refusal is the lane's to say, in its tally: a sender cannot make the router's log the cost.
        if (senderSlot == 0xFF) {
            coop::prop_act_host::NoteBadSender();
            break;
        }
        if (msg.payloadLen != sizeof(net::PropActRequestPayload)) {
            coop::prop_act_host::NoteShortPayload(senderSlot);
            break;
        }
        net::PropActRequestPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::prop_act_host::OnRequest(p, senderSlot);
        break;
    }
    case net::ReliableKind::PropActCommit: {
        // CLIENT->HOST: the client's verb on a granted prop ran or did not. On a commit the host destroys the prop
        // itself and tells the other peers (coop::prop_act_host). Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: PropActCommit received on a client -- dropping");
            break;
        }
        const uint8_t senderSlot = (msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers)
                                       ? static_cast<uint8_t>(msg.senderPeerSlot)
                                       : static_cast<uint8_t>(0xFF);
        if (senderSlot == 0xFF) {
            coop::prop_act_host::NoteBadSender();
            break;
        }
        if (msg.payloadLen != sizeof(net::PropActCommitPayload)) {
            coop::prop_act_host::NoteShortPayload(senderSlot);
            break;
        }
        net::PropActCommitPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::prop_act_host::OnCommit(p, senderSlot);
        break;
    }
    case net::ReliableKind::PropActReply: {
        // HOST->CLIENT: the host's answer to this client's take or use of a shared prop: a grant replays the verb, a
        // refusal shows a line (coop::prop_act_request). Never relayed.
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 ||
            msg.payloadLen != sizeof(net::PropActReplyPayload)) {
            UE_LOGW("event_feed: PropActReply dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::PropActReplyPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::prop_act_request::OnReply(p);
        break;
    }
    case net::ReliableKind::KerfusIntent: {
        // CLIENT->HOST a Kerfus verb its gate refused: on/off, fix the servers, pat. The host resolves
        // the Kerfus by its prop eid within the sender's reach and runs the same verb on its copy; the
        // resolve, the reach and the rate live in the module, the format here. coop::kerfus_intent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: KerfusIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: KerfusIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::KerfusIntentPayload)) {
            UE_LOGW("event_feed: KerfusIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::KerfusIntentPayload));
            break;
        }
        net::KerfusIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::kerfus_intent::OnIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::BroomStroke: {
        // CLIENT->HOST broom stroke. The client refused its own stroke at the montage notify and
        // sent what it read of its holder; the host runs the game's stroke on its mirror of that
        // client's broom with those reads answered. coop::broom_stroke::OnBroomStroke.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: BroomStroke received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: BroomStroke from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::BroomStrokePayload)) {
            UE_LOGW("event_feed: BroomStroke payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::BroomStrokePayload));
            break;
        }
        net::BroomStrokePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // Strict on format: a stroke carrying any non-finite value is refused whole.
        const float vals[] = {p.startX, p.startY, p.startZ, p.endX, p.endY, p.endZ,
                              p.fwdX,   p.fwdY,   p.fwdZ,   p.velX, p.velY, p.velZ};
        bool finite = true;
        for (float v : vals) finite = finite && std::isfinite(v);
        if (!finite) {
            UE_LOGW("event_feed: BroomStroke with a non-finite value from slot=%d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        coop::broom_stroke::OnBroomStroke(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::ThrowIntent: {       // CLIENT->HOST throw of a puppet-held clump or Erie
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: ThrowIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: ThrowIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::ThrowIntentPayload)) {
            UE_LOGW("event_feed: ThrowIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::ThrowIntentPayload));
            break;
        }
        net::ThrowIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.eid == 0) {
            UE_LOGW("event_feed: ThrowIntent eid==0 -- dropping");
            break;
        }
        UE_LOGI("[THROW-INTENT] RECEIVED eid=%u slot=%d mode=%u", p.eid, msg.senderPeerSlot, p.mode);
        const ue_wrap::FVector dir{p.dirX, p.dirY, p.dirZ};
        const uint8_t slot = static_cast<uint8_t>(msg.senderPeerSlot);
        if (!coop::erie_carry::OnThrowIntent(slot, p.eid, p.mode, dir))
            coop::trash_channel::OnThrowIntent(session, p.eid, p.mode, dir, slot);
        break;
    }
    case net::ReliableKind::PileResyncRequest:  // STAGED -- ID reserved, no sender or handler yet; the
                                                // host's receive edge refuses it until one is built
        UE_LOGI("event_feed: STAGED ReliableKind=%u from slot=%d -- no handler yet",
                static_cast<unsigned>(msg.kind), msg.senderPeerSlot);
        break;
    case net::ReliableKind::PropDropIntent: {   // CLIENT->HOST -- client placed a keyed world
                                                // prop it had picked up; the HOST re-spawns it
                                                // authoritatively by Key + broadcasts.
                                                // Host-authoritative (the GrabIntent shape).
                                                // coop::prop_drop_intent.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: PropDropIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: PropDropIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::PropDropIntentPayload)) {
            UE_LOGW("event_feed: PropDropIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropDropIntentPayload));
            break;
        }
        net::PropDropIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::prop_drop_intent::OnPropDropIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::ReelEjectIntent: {  // CLIENT->HOST -- a caddy/reelbox eject birthed a
                                                // reel prop in the client's hands; the HOST authors
                                                // it (class-whitelisted to the reel lineage).
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: ReelEjectIntent received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: ReelEjectIntent from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::PropDropIntentPayload)) {
            UE_LOGW("event_feed: ReelEjectIntent payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropDropIntentPayload));
            break;
        }
        net::PropDropIntentPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::prop_drop_intent::OnReelEjectIntent(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::RoachConsumed: {  // CLIENT->HOST -- a native eat/stomp destroyed a
                                              // roach component locally; the host deletes its
                                              // nearest roach and the next RoachState converges
                                              // every peer. Role/sender validation lives in
                                              // roach_sync::OnConsumedIntent.
        if (msg.payloadLen != sizeof(net::RoachConsumedPayload)) {
            UE_LOGW("event_feed: RoachConsumed payload of the wrong size (%zu, not %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::RoachConsumedPayload));
            break;
        }
        net::RoachConsumedPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::roach_sync::OnConsumedIntent(p, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::PingAsk: {  // CLIENT->HOST -- mark this spot; coop::ping judges the sender, the point and the rate
        if (msg.payloadLen != sizeof(net::PingAskPayload)) {
            coop::ping::NoteRefused(msg.senderPeerSlot, coop::ping::Refusal::Size);
            break;
        }
        net::PingAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::ping::OnAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::Ping: {  // HOST->CLIENTS -- a player's mark; coop::ping judges its slot and point
        if (msg.payloadLen != sizeof(net::PingPayload)) break;
        net::PingPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::ping::OnPing(p);
        break;
    }
    default:
        return false;  // not an intent-family kind -> event_feed tries the next family
    }
    return true;  // an intent-family kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
