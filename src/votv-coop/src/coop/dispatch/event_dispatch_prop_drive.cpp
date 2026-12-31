// coop/dispatch/event_dispatch_prop_drive.cpp -- the reliable kinds of world props and world state that no family file
// of its own carries: a driven prop's stream and its syncer, a prop that ends by its own act, a second hold refused,
// containers and pries, hand records, covers, dingus finds, plants, floods, sounds, the ATV, spills, buckets and spawner
// rolls. The machines a player runs are event_dispatch_prop_device.cpp's, a world food's event_dispatch_food.cpp's, the
// ambient creatures' and fixtures' event_dispatch_ambient.cpp's and the developer reports' event_dispatch_dev.cpp's.
// Each case validates at the trust boundary and hands off to its module. The switch below is the family's membership
// declaration; nothing re-lists it.
// Family contract per coop/dispatch/event_dispatch.h: true iff msg.kind is in it.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/element/registry.h"
#include "coop/photo/photo_flash_sync.h"  // a camera's shutter and flash, every player's
#include "coop/items/item_contents.h"      // the host's count of a held item, set on its holder
#include "coop/interactables/cremator_fuel.h"  // the cremator's fuel, valve and nozzle, the host's
#include "coop/props/bucket_level_judge.h"  // a client's carried bucket's water level, the host's to judge
#include "coop/props/bucket_pour.h"  // a client's tipped bucket's pour, the host's to spawn
#include "coop/world/plant_edit_gate.h"
#include "coop/world/plant_sync.h"
#include "coop/props/printer_sync.h"
#include "coop/world/flood_sync.h"
#include "coop/world/sound_relay.h"
#include "coop/interactables/atv_host_judge.h"
#include "coop/interactables/atv_host_sync.h"
#include "coop/props/prop_drive_stream.h"  // the driven-prop end edge
#include "coop/props/prop_hold_claim.h"    // the client's receiver of a refused hold
#include "coop/props/self_end.h"           // a prop that ends by its own act: both sides' receivers
#include "coop/props/dingus_sync.h"  // a found dingus: a client's report, the host's word
#include "coop/props/prop_pry_host.h"      // a client's pry ask, judged by the host
#include "coop/props/prop_pry_sync.h"      // the host's pried-prop state, applied by a client
#include "coop/props/velocity_stick.h"     // a blade's stick: the host's state, a client's ask
#include "coop/props/hand_tool_show.h"     // what a held tool does, to be seen
#include "coop/player/hand_record_sync.h"  // a held item's own record on its hand mirrors
#include "coop/world/cover_sync.h"  // the desk's back plates and the stations' doors
#include "coop/props/prop_syncer.h"        // the client's answer receiver
#include "coop/props/bucket_sync.h"        // a bucket's water and concrete: the host's rows, a client's asks
#include "coop/props/prop_syncer_host.h"   // the host's claim judge and a client's End

#include "coop/interactables/garbage_bin_sync.h"
#include "coop/interactables/door_dent_sync.h"  // a hit door's leaves, the host's
#include "coop/props/container_break.h"
#include "coop/world/ground_hose_sync.h"
#include "coop/world/light_string_sync.h"
#include "coop/world/spill_sync.h"
#include "coop/props/craft_sync.h"
#include "coop/props/scoop.h"
#include "coop/world/spawner_roll_intent.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/atv.h"   // ClampCharge: a host state's battery

#include <cmath>
#include <cstring>

namespace coop::event_feed {

namespace {

// Every basement flood message the dispatcher drops (the wrong way, the wrong length or malformed) is counted on one
// counter, logged at the first and each power of two.
void DropFlood(const net::Session::ReliableMessage& msg) {
    static uint64_t s_dropped = 0;
    const uint64_t n = ++s_dropped;
    if ((n & (n - 1)) == 0)
        UE_LOGW("event_feed: a flood message dropped (the wrong way, of %zu bytes or malformed), from slot %d: %llu so far",
                static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot, static_cast<unsigned long long>(n));
}

// A printed model's bounds in whole centimetres, as a stand-in box is built from them: a half extent from 0 to 40 m and a
// centre within 40 m either side of the mesh's origin. A box past that would be a physics body of a size no print has.
bool PrintBoundsSane(const int16_t half[3], const int16_t centre[3]) {
    constexpr int kMaxCm = 4000;
    for (int i = 0; i < 3; ++i)
        if (half[i] < 0 || half[i] > kMaxCm || centre[i] < -kMaxCm || centre[i] > kMaxCm) return false;
    return true;
}

}  // namespace

bool HandlePropDriveEvent(net::Session& session,
                          const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::PropDriveEnd: {
        // A driven prop's stream closed: the host's to all, or a syncing client's to the host. Never
        // relayed; validated here and applied by the stream's receiver on the game thread.
        if (msg.payloadLen < sizeof(net::PropDriveEndPayload)) {
            UE_LOGW("event_feed: PropDriveEnd payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropDriveEndPayload));
            break;
        }
        net::PropDriveEndPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        const float vals[12] = { p.x, p.y, p.z, p.pitch, p.yaw, p.roll,
                                 p.linVelX, p.linVelY, p.linVelZ, p.angVelX, p.angVelY, p.angVelZ };
        bool finite = true;
        for (float v : vals) { if (!std::isfinite(v)) { finite = false; break; } }
        if (!finite) { UE_LOGW("event_feed: PropDriveEnd floats non-finite -- dropping"); break; }
        if (std::fabs(p.x) > net::kMaxCoord || std::fabs(p.y) > net::kMaxCoord ||
            std::fabs(p.z) > net::kMaxCoord) {
            UE_LOGW("event_feed: PropDriveEnd location out of bounds (%.1f,%.1f,%.1f) -- dropping",
                    p.x, p.y, p.z);
            break;
        }
        if (p.eid == 0u || p.eid == coop::element::kInvalidId ||
            !coop::element::Registry::IsAllowedHostAllocatedEid(p.eid)) {
            UE_LOGW("event_feed: PropDriveEnd eid=0x%08x not a valid host-allocated id -- dropping", p.eid);
            break;
        }
        if (session.role() == net::Role::Host) {
            // A client's End for a prop it syncs: the host judges it against the row's syncer and
            // generation, and re-publishes it; the stream's receiver is the client side.
            if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
                UE_LOGW("event_feed: PropDriveEnd from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
                break;
            }
            ::coop::prop_syncer_host::OnClientEnd(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
            break;
        }
        ::coop::prop_syncer::OnHostEnd(p.eid, p.gen);   // the entry of the generation the host ended goes
        ::coop::prop_drive_stream::OnEnd(p);   // the router is on the game thread; PropRelease's shape
        break;
    }
    case net::ReliableKind::PropSyncClaim: {
        // CLIENT->HOST: this client's interaction moves a prop and it asks to be its syncer. The host
        // judges the claim and answers it (coop::prop_syncer_host::OnClaim). Never relayed.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: PropSyncClaim received on a client -- dropping");
            break;
        }
        if (msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: PropSyncClaim from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::PropSyncClaimPayload)) {
            UE_LOGW("event_feed: PropSyncClaim payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropSyncClaimPayload));
            break;
        }
        net::PropSyncClaimPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len > sizeof(p.key.data) || p.eid == 0u ||
            !coop::element::Registry::IsAllowedHostAllocatedEid(p.eid)) {
            UE_LOGW("event_feed: PropSyncClaim eid=0x%08x key.len=%u malformed -- dropping", p.eid,
                    static_cast<unsigned>(p.key.len));
            break;
        }
        ::coop::prop_syncer_host::OnClaim(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::PropSyncAnswer: {
        // HOST->CLIENT: the host's verdict on a claim, or the end of a row it granted. Host-authored: a
        // client's copy is refused at the host's receive edge (client_authorship.h).
        if (msg.payloadLen < sizeof(net::PropSyncAnswerPayload)) {
            UE_LOGW("event_feed: PropSyncAnswer payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropSyncAnswerPayload));
            break;
        }
        net::PropSyncAnswerPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.eid == 0u || p.result < static_cast<uint8_t>(net::PropSyncResult::Granted) ||
            p.result > static_cast<uint8_t>(net::PropSyncResult::Refused) ||
            p.refusal >= net::kPropSyncRefusalCount) {
            UE_LOGW("event_feed: PropSyncAnswer eid=0x%08x result=%u refusal=%u malformed -- dropping", p.eid,
                    static_cast<unsigned>(p.result), static_cast<unsigned>(p.refusal));
            break;
        }
        ::coop::prop_syncer::OnAnswer(p);
        break;
    }
    case net::ReliableKind::PropSelfEnd: {
        // A prop that ends by its own act (coop/props/self_end): the host takes a client's contact and answer, a client
        // the host's question. Never relayed. The world-ready and authorship checks are the module's.
        using Refusal = ::coop::self_end::Refusal;
        const bool host = session.role() == net::Role::Host;
        if (msg.payloadLen != sizeof(net::PropSelfEndPayload)) {
            ::coop::self_end::NoteRefused(Refusal::Malformed, msg.senderPeerSlot);
            break;
        }
        net::PropSelfEndPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        const auto word = static_cast<net::PropSelfEndWord>(p.word);
        const bool rightWay =
            host ? (msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers &&
                    (word == net::PropSelfEndWord::Contact || word == net::PropSelfEndWord::Seen ||
                     word == net::PropSelfEndWord::Unseen))
                 : (msg.senderPeerSlot == 0 && word == net::PropSelfEndWord::Look);
        if (!rightWay) {
            ::coop::self_end::NoteRefused(Refusal::WrongWay, msg.senderPeerSlot);
            break;
        }
        bool sane = p.eid != 0 && coop::element::Registry::IsAllowedHostAllocatedEid(p.eid) && !p._pad[0] &&
                    !p._pad[1] && !p._pad[2];
        for (const float v : p.place) sane = sane && std::isfinite(v) && std::fabs(v) <= net::kMaxCoord;
        if (!sane) {
            ::coop::self_end::NoteRefused(Refusal::Malformed, msg.senderPeerSlot);
            break;
        }
        if (host) ::coop::self_end::OnHostMessage(session, p, msg.senderPeerSlot);
        else      ::coop::self_end::OnClientMessage(p);
        break;
    }
    case net::ReliableKind::PropHoldRefused: {
        // HOST->CLIENTS: the host kept another hold of a prop and refused this one. Host-authored: a client's copy
        // is refused at the host's receive edge (client_authorship.h).
        if (session.role() == net::Role::Host) {
            UE_LOGW("event_feed: PropHoldRefused received on the host -- dropping");
            break;
        }
        if (msg.payloadLen < sizeof(net::PropHoldRefusedPayload)) {
            UE_LOGW("event_feed: PropHoldRefused payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PropHoldRefusedPayload));
            break;
        }
        net::PropHoldRefusedPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len > sizeof(p.key.data) || p.holdGen == 0 || p.slot < 1 || p.slot >= net::kMaxPeers ||
            (p.holder >= net::kMaxPeers && p.holder != net::kHoldRefusedPinned) || p.holder == p.slot) {
            UE_LOGW("event_feed: PropHoldRefused slot=%u holder=%u hold=%u key.len=%u malformed -- dropping",
                    static_cast<unsigned>(p.slot), static_cast<unsigned>(p.holder),
                    static_cast<unsigned>(p.holdGen), static_cast<unsigned>(p.key.len));
            break;
        }
        ::coop::prop_hold_claim::OnRefused(p);
        break;
    }
    case net::ReliableKind::HandRecord: {
        // Any peer to the host, the host to all (coop/player/hand_record_sync); chunked.
        if (msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: HandRecord from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::BlobChunkPayload)) break;
        net::BlobChunkPayload c{};
        std::memcpy(&c, msg.payload, sizeof(c));
        ::coop::hand_record_sync::OnChunk(c, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::CoverState:
    case net::ReliableKind::CoverIntent: {
        // CoverState HOST->ALL (op 5 to one asker), CoverIntent CLIENT->HOST (coop/world/cover_sync). Exact length.
        const bool intent = msg.kind == net::ReliableKind::CoverIntent;
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen != sizeof(net::CoverPayload)) {
            UE_LOGW("event_feed: a cover message the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::CoverPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (intent) ::coop::cover_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::cover_sync::OnState(p);
        break;
    }
    case net::ReliableKind::DingusFound:
    case net::ReliableKind::DingusReport: {
        // DingusFound HOST->ALL, DingusReport CLIENT->HOST (coop/props/dingus_sync). Exact length, then a well-formed key.
        const bool report = msg.kind == net::ReliableKind::DingusReport;
        static_assert(sizeof(net::DingusFoundPayload) == sizeof(net::DingusReportPayload));
        if (report != (session.role() == net::Role::Host) || msg.payloadLen != sizeof(net::DingusReportPayload)) {
            ::coop::dingus_sync::CountDropped(msg.senderPeerSlot, msg.payloadLen);
            break;
        }
        net::WireKey key{};
        std::memcpy(&key, msg.payload, sizeof(key));
        if (!::coop::dingus_sync::WireKeyWellFormed(key)) {
            ::coop::dingus_sync::CountDropped(msg.senderPeerSlot, msg.payloadLen);
            break;
        }
        if (report) {
            net::DingusReportPayload p{};
            p.key = key;
            ::coop::dingus_sync::OnReport(msg.senderPeerSlot, p);
        } else {
            net::DingusFoundPayload p{};
            p.key = key;
            ::coop::dingus_sync::OnFound(p);
        }
        break;
    }
    case net::ReliableKind::PlantState:
    case net::ReliableKind::PlantEdit: {
        // PlantState HOST->ALL, PlantEdit CLIENT->HOST.
        const bool edit = msg.kind == net::ReliableKind::PlantEdit;
        if (edit != (session.role() == net::Role::Host)) {
            UE_LOGW("event_feed: a plant message the wrong way from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::PlantStatePayload)) {
            UE_LOGW("event_feed: plant payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::PlantStatePayload));
            break;
        }
        net::PlantStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.alive > 1 || p.hideDirt > 1 || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(p.pitch) ||
            !std::isfinite(p.yaw) || !std::isfinite(p.roll) || !std::isfinite(p.grow) || !std::isfinite(p.fertilizer) ||
            !std::isfinite(p.water) || !std::isfinite(p.fruitGrow) || !std::isfinite(p.dryness)) {
            UE_LOGW("event_feed: plant message malformed -- dropping");
            break;
        }
        if (edit) ::coop::plant_edit_gate::OnEdit(static_cast<uint8_t>(msg.senderPeerSlot), p);
        else ::coop::plant_sync::OnState(p);
        break;
    }
    case net::ReliableKind::PhotoFlashAsk: {
        // CLIENT->HOST a photo its player took (coop/photo/photo_flash_sync).
        if (session.role() != net::Role::Host || msg.payloadLen != sizeof(net::PhotoFlashAskPayload)) {
            UE_LOGW("event_feed: a photo flash row the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::PhotoFlashAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::photo_flash_sync::OnAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::CraftRecipe: {
        // HOST->ALL a recipe the host's save learned (coop/props/craft_sync).
        if (session.role() == net::Role::Host || msg.senderPeerSlot != 0 ||
            msg.payloadLen != sizeof(net::CraftRecipePayload)) {
            UE_LOGW("event_feed: a learned recipe the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::CraftRecipePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        p.name[sizeof(p.name) - 1] = 0;
        ::coop::craft_sync::OnRecipe(p);
        break;
    }
    case net::ReliableKind::CraftAsk: {
        // CLIENT->HOST a craft its player picked at a workbench (coop/props/craft_sync).
        if (session.role() != net::Role::Host || msg.payloadLen != sizeof(net::CraftAskPayload)) {
            UE_LOGW("event_feed: a craft ask the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::CraftAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        p.result[sizeof(p.result) - 1] = 0;
        ::coop::craft_sync::OnAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::CrematorFuel: {
        // HOST->ALL (coop/interactables/cremator_fuel). Exact length.
        net::CrematorFuelPayload p{};
        if (session.role() == net::Role::Host || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: a cremator fuel row the wrong way or of %zu bytes -- dropping",
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len > sizeof(p.key.data) || p.pouring > 1 || p.nozzleInCan > 1 || !std::isfinite(p.gas)) {
            UE_LOGW("event_feed: a cremator fuel row malformed -- dropping");
            break;
        }
        ::coop::cremator_fuel::OnCrematorFuel(p);
        break;
    }
    case net::ReliableKind::BucketPourAsk: {
        // CLIENT->HOST (coop/props/bucket_pour). Exact length.
        net::BucketPourAskPayload p{};
        if (session.role() != net::Role::Host || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: a bucket pour the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.eid == 0 || p.count == 0 || p.count > net::kBucketPourMaxBlobs) {
            UE_LOGW("event_feed: a bucket pour malformed -- dropping");
            break;
        }
        ::coop::bucket_pour::OnAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::BucketLevelAsk: {
        // CLIENT->HOST (coop/props/bucket_level_judge). Exact length.
        net::BucketLevelAskPayload p{};
        if (session.role() != net::Role::Host || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: a bucket level the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.eid == 0 || !std::isfinite(p.level) || p.level < 0.f || p.level > 1000.f) {
            UE_LOGW("event_feed: a bucket level malformed -- dropping");
            break;
        }
        ::coop::bucket_level_judge::OnAsk(msg.senderPeerSlot, p.eid, p.level);
        break;
    }
    case net::ReliableKind::FloodState:
    case net::ReliableKind::FloodIntent: {
        // FloodState HOST->ALL, FloodIntent CLIENT->HOST.
        const bool intent = msg.kind == net::ReliableKind::FloodIntent;
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen != sizeof(net::FloodPayload)) {
            DropFlood(msg);
            break;
        }
        net::FloodPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.damaged > 1 || p.op > net::kFloodOpFix || !std::isfinite(p.level)) {
            DropFlood(msg);
            break;
        }
        if (intent) ::coop::flood_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::flood_sync::OnState(p);
        break;
    }
    case net::ReliableKind::PrintAsk:
    case net::ReliableKind::PrintReply:
    case net::ReliableKind::PrintedState:
    case net::ReliableKind::PrintedIntent: {
        // The 3D printer's lane (coop/props/printer_sync): each kind its exact length, the right way, and its text
        // lengths inside their fields.
        const auto k = msg.kind;
        const bool toHost = k == net::ReliableKind::PrintAsk || k == net::ReliableKind::PrintedIntent;
        const size_t want = k == net::ReliableKind::PrintAsk        ? sizeof(net::PrintAskPayload)
                            : k == net::ReliableKind::PrintReply    ? sizeof(net::PrintReplyPayload)
                            : k == net::ReliableKind::PrintedState ? sizeof(net::PrintedStatePayload)
                                                                   : sizeof(net::PrintedIntentPayload);
        if (toHost != (session.role() == net::Role::Host) || msg.payloadLen != want) {
            UE_LOGW("event_feed: a printer message the wrong way or the wrong length from slot %d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (k == net::ReliableKind::PrintAsk) {
            net::PrintAskPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            if (!p.printerEid || !p.nameLen || p.nameLen > net::kPrintNameMax) break;
            bool tailZero = true;  // the name's bytes past its length are zero, as a sender's own struct leaves them
            for (int i = p.nameLen; i < net::kPrintNameMax; ++i) tailZero = tailZero && p.name[i] == 0;
            if (!tailZero) break;
            ::coop::printer_sync::OnAsk(msg.senderPeerSlot, p);
        } else if (k == net::ReliableKind::PrintReply) {
            net::PrintReplyPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            if (!p.printerEid || p.reason > net::kPrintReplyNoPrinter || p.pad[0] || p.pad[1] || p.pad[2]) break;
            ::coop::printer_sync::OnReply(p);
        } else if (k == net::ReliableKind::PrintedState) {
            net::PrintedStatePayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            if (!p.eid || p.op > net::kPrintedGone || p.keyLen > net::kPrintKeyMax || p.nameLen > net::kPrintNameMax ||
                p.pad2)
                break;
            if (p.op == net::kPrintedBorn &&
                (!p.nameLen || !PrintBoundsSane(p.half, p.centre) || !std::isfinite(p.loc[0]) || !std::isfinite(p.loc[1]) || !std::isfinite(p.loc[2]) ||
                 !std::isfinite(p.rot[0]) || !std::isfinite(p.rot[1]) || !std::isfinite(p.rot[2])))
                break;
            ::coop::printer_sync::OnState(p);
        } else {
            net::PrintedIntentPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            if (!p.eid || p.op > net::kPrintedBite || p.value > 1 || p.pad) break;
            ::coop::printer_sync::OnIntent(msg.senderPeerSlot, p);
        }
        break;
    }
    case net::ReliableKind::PrinterJob:
    case net::ReliableKind::PrinterJobEnd: {
        // HOST->ALL (coop/props/printer_sync): the exact length, the right way, every float finite and a model name
        // that fits its field.
        const bool begin = msg.kind == net::ReliableKind::PrinterJob;
        const size_t want = begin ? sizeof(net::PrinterJobPayload) : sizeof(net::PrinterJobEndPayload);
        if (session.role() == net::Role::Host || msg.payloadLen != want) {
            UE_LOGW("event_feed: a printer job message the wrong way or the wrong length from slot %d -- dropping",
                    msg.senderPeerSlot);
            break;
        }
        if (begin) {
            net::PrinterJobPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            const float v[] = {p.meshLoc[0], p.meshLoc[1], p.meshLoc[2], p.offset[0], p.offset[1], p.offset[2],
                               p.s,          p.hz,         p.headX,      p.headY,     p.moverY};
            bool sane = p.printerEid && p.job && p.nameLen && p.nameLen <= net::kPrintNameMax &&
                        p.flags <= net::kPrinterJobResumed;
            for (const uint8_t b : p.pad2) sane = sane && b == 0;
            sane = sane && PrintBoundsSane(p.half, p.centre);
            for (const float f : v) sane = sane && std::isfinite(f) && std::fabs(f) <= 1.0e6f;
            if (!sane) break;
            ::coop::printer_sync::OnJob(p);
        } else {
            net::PrinterJobEndPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            if (!p.printerEid || !p.job || p.reason > net::kPrinterJobGone || p.pad) break;
            ::coop::printer_sync::OnJobEnd(p);
        }
        break;
    }
    case net::ReliableKind::SoundAt: {
        // Exact length, and the layout's zero pad. The direction is OnSoundAt's: the host hears clients, a client the host.
        if (msg.payloadLen != sizeof(net::SoundAtPayload)) {
            UE_LOGW("event_feed: a SoundAt of %zu bytes from slot %d -- dropping", static_cast<size_t>(msg.payloadLen),
                    msg.senderPeerSlot);
            break;
        }
        net::SoundAtPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.pad != 0) {
            UE_LOGW("event_feed: a SoundAt with a nonzero pad from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        ::coop::sound_relay::OnSoundAt(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::AtvHostState:
    case net::ReliableKind::AtvRequest: {
        // AtvHostState HOST->ALL, AtvRequest CLIENT->HOST.
        const bool request = msg.kind == net::ReliableKind::AtvRequest;
        if (request != (session.role() == net::Role::Host)) {
            UE_LOGW("event_feed: an ATV host message the wrong way from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::AtvHostPayload)) {
            UE_LOGW("event_feed: ATV host payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::AtvHostPayload));
            break;
        }
        net::AtvHostPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // A request's body is the judge's to refuse: a malformed one that still names its ATV is answered.
        if (request) {
            ::coop::atv_host_judge::OnRequest(msg.senderPeerSlot, p);
            break;
        }
        if (!std::isfinite(p.fuel) || !std::isfinite(p.health) || p.moduleCount > sizeof(p.modules)) {
            UE_LOGW("event_feed: ATV host state malformed -- dropping");
            break;
        }
        // The battery is -1 (none fitted) or a finite charge of 0 or more, brought into the field's range (the game's solar
        // charge leaves it a fraction past 100); any other value is not read, the state's other fields are.
        if (p.flags & net::kAtvHostBattery) {
            if (std::isfinite(p.battery) && (p.battery == -1.f || p.battery >= 0.f)) {
                if (p.battery >= 0.f) p.battery = ue_wrap::atv::ClampCharge(p.battery);
            } else {
                UE_LOGW("event_feed: ATV host state carries a battery that is neither -1 nor a charge -- its battery is not read");
                p.flags = static_cast<uint8_t>(p.flags & ~net::kAtvHostBattery);
            }
        }
        ::coop::atv_host_sync::OnState(p);
        break;
    }
    case net::ReliableKind::SpillState:
    case net::ReliableKind::SpillIntent: {
        // SpillState HOST->ALL, SpillIntent CLIENT->HOST.
        const bool intent = msg.kind == net::ReliableKind::SpillIntent;
        if (intent != (session.role() == net::Role::Host)) {
            UE_LOGW("event_feed: a spill message the wrong way from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::SpillPayload)) {
            UE_LOGW("event_feed: spill payload too short (%zu < %zu)", static_cast<size_t>(msg.payloadLen),
                    sizeof(net::SpillPayload));
            break;
        }
        net::SpillPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (intent) ::coop::spill_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::spill_sync::OnState(p);
        break;
    }
    case net::ReliableKind::SpillPour:
    case net::ReliableKind::SpillPourIntent: {
        // SpillPour HOST->ALL, SpillPourIntent CLIENT->HOST.
        const bool intent = msg.kind == net::ReliableKind::SpillPourIntent;
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen < sizeof(net::SpillPourPayload)) {
            UE_LOGW("event_feed: a malformed or misdirected pour from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        net::SpillPourPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (intent) ::coop::spill_sync::OnPourIntent(msg.senderPeerSlot, p);
        else ::coop::spill_sync::OnPour(p);
        break;
    }
    case net::ReliableKind::SpawnerRollIntent: {
        // CLIENT->HOST. The payload's length and fields, the place and the slot's range are the lane's to judge, and
        // count.
        if (session.role() != net::Role::Host) {
            UE_LOGW("event_feed: a misdirected SpawnerRollIntent from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        ::coop::spawner_roll_intent::OnIntent(session, msg.senderPeerSlot, msg.payload, msg.payloadLen);
        break;
    }
    case net::ReliableKind::ScoopAsk: {
        // CLIENT->HOST. The pile, the place and the sender's reach are the lane's to judge (coop::scoop).
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(net::ScoopAskPayload)) {
            UE_LOGW("event_feed: a malformed or misdirected ScoopAsk from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        net::ScoopAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.what > net::scoop_what::kGrave) {
            UE_LOGW("event_feed: a ScoopAsk of an unknown kind from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        ::coop::scoop::OnAsk(static_cast<uint8_t>(msg.senderPeerSlot), p);
        break;
    }
    case net::ReliableKind::GarbageBinState: {
        // HOST->ALL, a chunked blob. The payload's size, the side of the link, the body's every length and its version
        // are the module's to judge, counted there.
        ::coop::garbage_bin_sync::OnChunk(session, msg.payload, msg.payloadLen, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::ContainerBreakRequest: {
        // CLIENT->HOST op 1, HOST->the requester op 2 or 3. The payload's exact size, the direction, the op and every
        // field are the module's to judge, counted there.
        ::coop::props::container_break::OnMessage(session, msg.senderPeerSlot, msg.payload, msg.payloadLen);
        break;
    }
    case net::ReliableKind::PryAsk: {
        // CLIENT->HOST: a client's crowbar pry of a plank, a radiator or a security TV, asked instead of run. Never
        // relayed. The host's judge (reach, the crowbar last held, class, still stuck) is coop::prop_pry_host.
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: PryAsk dropped (role or sender slot %d)", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen != sizeof(net::PryAskPayload)) {
            UE_LOGW("event_feed: PryAsk from slot %d dropped (length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::PryAskPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data) || !std::isfinite(p.kickX) || !std::isfinite(p.kickY) ||
            !std::isfinite(p.kickZ)) {
            UE_LOGW("event_feed: PryAsk from slot %d dropped (key length %u or a kick that is not a number)",
                    msg.senderPeerSlot, static_cast<unsigned>(p.key.len));
            break;
        }
        coop::prop_pry_host::OnAsk(session, p, static_cast<uint8_t>(msg.senderPeerSlot));
        break;
    }
    case net::ReliableKind::DoorDentState: {
        // HOST->ALL a hit door's leaves (coop/interactables/door_dent_sync).
        if (session.role() == net::Role::Host || msg.payloadLen != sizeof(net::DoorDentStatePayload)) {
            UE_LOGW("event_feed: a door dent row the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::DoorDentStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len > sizeof(p.key.data)) break;
        ::coop::door_dent_sync::OnState(p);
        break;
    }
    case net::ReliableKind::PryState: {
        // HOST->CLIENT: a pried prop's state. Never relayed; a host has no one to take it from. The receiver is
        // coop::prop_pry_sync::OnState, which counts a key that resolves to no prop here.
        if (session.role() != net::Role::Client) {
            UE_LOGW("event_feed: PryState received on the host -- dropping");
            break;
        }
        if (msg.payloadLen != sizeof(net::PryStatePayload)) {
            UE_LOGW("event_feed: PryState dropped (length %zu)", static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::PryStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data) || (p.brokenMask & ~0x0Fu) != 0) {
            UE_LOGW("event_feed: PryState dropped (key length %u or a joint mask %02x past four joints)",
                    static_cast<unsigned>(p.key.len), static_cast<unsigned>(p.brokenMask));
            break;
        }
        coop::prop_pry_sync::OnState(p);
        break;
    }
    case net::ReliableKind::VelocityStick:
    case net::ReliableKind::VelocityStickAsk: {
        // VelocityStick HOST->CLIENT, VelocityStickAsk CLIENT->HOST: a thrown blade's stick (coop/props/velocity_stick).
        // Never relayed. The exact size, the direction, both keys, the stuck value and every number are checked here; the
        // host's judge of an ask is the lane's.
        const bool ask = msg.kind == net::ReliableKind::VelocityStickAsk;
        const bool fromOk = ask ? (session.role() == net::Role::Host && msg.senderPeerSlot >= 1 &&
                                   msg.senderPeerSlot < net::kMaxPeers)
                                : (session.role() == net::Role::Client && msg.senderPeerSlot == 0);
        if (!fromOk || msg.payloadLen != sizeof(net::VelocityStickPayload)) {
            UE_LOGW("event_feed: %s dropped (role, sender slot %d or length %zu)", ask ? "VelocityStickAsk" : "VelocityStick",
                    msg.senderPeerSlot, static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::VelocityStickPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        const bool numbers = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::isfinite(p.pitch) &&
                             std::isfinite(p.yaw) && std::isfinite(p.roll);
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data) || p.struckKey.len > sizeof(p.struckKey.data) ||
            p.stuck > net::kVelocityStuckQuiet || !numbers) {
            UE_LOGW("event_feed: %s from slot %d dropped (a key length, the stuck value %u or a pose that is not a number)",
                    ask ? "VelocityStickAsk" : "VelocityStick", msg.senderPeerSlot, static_cast<unsigned>(p.stuck));
            break;
        }
        if (ask) coop::velocity_stick::OnAsk(p, static_cast<uint8_t>(msg.senderPeerSlot));
        else coop::velocity_stick::OnState(p);
        break;
    }
    case net::ReliableKind::HandToolShow: {
        // A client's is its own hand's, taken by the link's slot; the host's names the holder.
        const bool fromOk = session.role() == net::Role::Host ? msg.senderPeerSlot > 0 : msg.senderPeerSlot == 0;
        if (!fromOk || msg.payloadLen != sizeof(net::HandToolShowPayload)) {
            UE_LOGW("event_feed: HandToolShow dropped (role, sender slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        net::HandToolShowPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        coop::hand_tool_show::OnWire(p, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::BucketState:
        ::coop::bucket_sync::OnStateWire(msg.payload, msg.payloadLen, msg.senderPeerSlot);   // HOST->ALL: checked there
        break;
    case net::ReliableKind::GroundHoseState:
    case net::ReliableKind::GroundHoseIntent: {
        // GroundHoseState HOST->ALL, GroundHoseIntent CLIENT->HOST; both chunked blobs.
        const bool intent = msg.kind == net::ReliableKind::GroundHoseIntent;
        if (intent != (session.role() == net::Role::Host)) {
            UE_LOGW("event_feed: a garden hose message the wrong way from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::BlobChunkPayload)) break;
        net::BlobChunkPayload c{};
        std::memcpy(&c, msg.payload, sizeof(c));
        if (intent) ::coop::ground_hose_sync::OnIntentChunk(c, msg.senderPeerSlot);
        else ::coop::ground_hose_sync::OnStateChunk(c, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::LightString:
    case net::ReliableKind::LightStringAsk: {
        // LightString HOST->ALL, LightStringAsk CLIENT->HOST; both chunked blobs.
        const bool ask = msg.kind == net::ReliableKind::LightStringAsk;
        if (ask != (session.role() == net::Role::Host)) {
            UE_LOGW("event_feed: a string-of-lights message the wrong way from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::BlobChunkPayload)) break;
        net::BlobChunkPayload c{};
        std::memcpy(&c, msg.payload, sizeof(c));
        if (ask) ::coop::light_string_sync::OnAskChunk(c, msg.senderPeerSlot);
        else ::coop::light_string_sync::OnStateChunk(c, msg.senderPeerSlot);
        break;
    }
    case net::ReliableKind::ItemContentState: {
        // HOST->HOLDER (coop/items/item_contents). Exact length.
        net::ItemContentStatePayload p{};
        if (session.role() == net::Role::Host || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: an item content state the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        const bool keyed = p.key.len > 0 && p.key.len <= sizeof(p.key.data);
        if (p.op > net::kItemContentOpRestore || p.pad[0] != 0 || p.pad[1] != 0 || p.pad[2] != 0 || !std::isfinite(p.value) ||
            p.value < 0.f || (p.op == net::kItemContentOpRestore) == keyed) {
            UE_LOGW("event_feed: an item content state malformed -- dropping");
            break;
        }
        ::coop::item_contents::OnState(p);
        break;
    }
    default:
        return false;  // not a driven-prop kind -> event_feed tries the next family
    }
    return true;  // a driven-prop kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
