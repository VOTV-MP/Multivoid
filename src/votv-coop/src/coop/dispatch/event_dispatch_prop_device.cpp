// coop/dispatch/event_dispatch_prop_device.cpp -- the devices a player runs, each a host state to all and a client's ask
// to the host: the fire extinguisher (FireExtState, FireExtIntent), the GPU mining rig (MinerState, MinerIntent), the robot
// cleaner (RoombaState, RoombaIntent), the portable generator (GeneratorState, GeneratorIntent), the woodchipper
// (WoodchipperState, WoodchipperIntent), a state family's prop (PropActState: the chest, the bee box, the switches, the butter churn), the host's
// picture table (PictureId), a file of custom content asked for and denied (FileWant, FileDeny), the end of the host's list
// of that content (ContentListEnd), a printer model's file (PrinterModelRow), the skin file the host wears (SkinRow), a
// placed radio or TV (MediaDeviceState, one
// kind both ways), a player's metal detector check (DetectorPulse, one kind both ways: a client's to the host, the host's
// to the others), a level building's own prop (ChildPropBreak, ChildPropHitAsk), a guest's wall or nail (BuildPlaceAsk,
// BuildPlaceRefused) and a wire (WireAsk, WireBorn, WireCut). Each case
// validates at the trust boundary and hands off to its module. The switch below is the family's membership declaration; nothing re-lists it.
// Family contract per coop/dispatch/event_dispatch.h: returns true iff msg.kind is in this family.

#include "event_dispatch.h"  // co-located private header (src tree, not include/)

#include "coop/building/build_place.h"
#include "coop/content_fetch/content_fetch.h"  // a file asked for by its hash: FileWant, FileDeny
#include "coop/content_policy/content_lanes.h"  // a content kind's row and the end of the host's list
#include "coop/element/element.h"  // kInvalidId: an element id the wire never carries
#include "coop/props/prop_act_state.h"  // a state family's prop (a chest, a hive), the host's
#include "coop/props/roomba_sync.h"  // a robot cleaner's switch, the host's
#include "coop/interactables/generator_sync.h"  // a portable generator's fuel and switch, the host's
#include "coop/interactables/woodchipper_sync.h"
#include "coop/props/miner_bounds.h"  // what a mining rig can hold
#include "coop/props/miner_sync.h"   // a GPU mining rig's counts and points, the host's
#include "coop/player/chair_seat.h"        // a player's seat on a chair or a sofa
#include "ue_wrap/devices/sit_box.h"
#include "coop/props/child_prop_break.h"  // a bunkhouse door's break, the host's, and a client's swing at one
#include "coop/props/wire_sync.h"  // a wire drawn and cut, the host's
#include "coop/props/detector_sync.h"  // a player's metal detector check, shown to the others
#include "coop/props/fireext_sync.h"  // an extinguisher's thrust and a player's spray
#include "coop/world/media_device_sync.h"  // a placed radio's or TV's track and play state

#include "ue_wrap/core/log.h"

#include <cmath>
#include <cstring>

namespace coop::event_feed {

namespace {

// An extinguisher message's fields, checked before any lane sees them. A State is op 0 (a thrust) or op 1 (a spray); an
// Intent is op 2 (a spray's start or stop, with the hand's charge) or op 3 (a runaway ask: only `eid` is set).
bool FireExtWellFormed(bool intent, const net::FireExtPayload& p) {
    if (!std::isfinite(p.life) || p.life < -0.01f || p.life > 1.01f) return false;
    if (!intent) return p.op <= net::kFireExtOpSpray && p.on <= 1 && p.charged <= 1 && p.slot < net::kMaxPeers;
    if (p.op == net::kFireExtOpSprayAsk) return p.on <= 1;
    return p.op == net::kFireExtOpRunawayAsk && p.slot == 0 && p.on == 0 && p.charged == 0 && p.life == 0.f;
}

// A mining rig message's fields, checked before any lane sees them. A State is op 0 (a rig's numbers, `pad` its powered flag) or
// op 1 (the answer to an ask: `pad` the reason, `granted` equal to it being 0, the numbers unset, the item 0..3). An Intent is
// op 2 (a use: the item 0..2) or op 3 (a claim: no item); an intent carries nothing else.
bool MinerWellFormed(bool intent, const net::MinerPayload& p) {
    if (intent) {
        const bool numbersUnset = p.gpus == 0 && p.slots == 0 && p.fans == 0 && p.points == 0 && p.overheat == 0.f;
        if (!numbersUnset || p.granted != 0 || p.pad != 0) return false;
        if (p.op == net::kMinerOpAdd) return p.item <= net::kMinerItemFan;
        return p.op == net::kMinerOpClaim && p.item == 0;
    }
    if (p.op == net::kMinerOpState)
        return p.item == 0 && p.granted == 0 && p.pad <= 1 &&
               ::coop::miner_sync::InBounds(p.gpus, p.slots, p.fans, p.points, p.overheat);
    if (p.op != net::kMinerOpAnswer) return false;
    const bool numbersUnset = p.gpus == 0 && p.slots == 0 && p.fans == 0 && p.points == 0 && p.overheat == 0.f;
    return numbersUnset && p.item <= net::kMinerItemClaim && p.pad < net::kMinerReasonBudget &&
           p.granted == (p.pad == net::kMinerReasonGranted ? 1 : 0);
}

// Every mining rig message the dispatcher drops (the wrong way, the wrong length or out of range) is counted on one counter,
// logged at the first and each power of two.
void DropMiner(const net::Session::ReliableMessage& msg) {
    static uint64_t s_dropped = 0;
    const uint64_t n = ++s_dropped;
    if ((n & (n - 1)) == 0)
        UE_LOGW("event_feed: a mining rig message dropped (the wrong way, of %zu bytes or out of range), from slot %d: %llu so far",
                static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot, static_cast<unsigned long long>(n));
}

// Every extinguisher message the dispatcher drops (the wrong way, the wrong length or out of range) is counted on one
// counter, logged at the first and each power of two.
void DropFireExt(const net::Session::ReliableMessage& msg) {
    static uint64_t s_dropped = 0;
    const uint64_t n = ++s_dropped;
    if ((n & (n - 1)) == 0)
        UE_LOGW("event_feed: an extinguisher message dropped (the wrong way, of %zu bytes or out of range), from slot %d: "
                "%llu so far", static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot,
                static_cast<unsigned long long>(n));
}

// A detector check's fields, checked before the lane sees them. An empty check is flags 0 with every field 0; a found one has
// flags kDetectorFound, a hit within the world's bounds, a normal whose axes are -127..127 and whose length is a unit's
// (the sender rounds each axis to 1/127), and a strength byte. `slot` is not read here: the host takes the sender's own, a
// client's lane bounds-checks the one the host wrote.
bool DetectorWellFormed(const net::DetectorPulsePayload& p) {
    if (p.flags & ~net::kDetectorFound) return false;
    if (!(p.flags & net::kDetectorFound))
        return p.x == 0.f && p.y == 0.f && p.z == 0.f && p.nx == 0 && p.ny == 0 && p.nz == 0 && p.powr == 0;
    if (!(std::fabs(p.x) <= net::kMaxCoord && std::fabs(p.y) <= net::kMaxCoord && std::fabs(p.z) <= net::kMaxCoord)) return false;
    if (p.nx < -127 || p.ny < -127 || p.nz < -127) return false;
    // A unit normal is 127 long in these units; the sender's rounding of each axis moves that by under one, so 2 % either way.
    constexpr float kLoLen = 127.f * 0.98f, kHiLen = 127.f * 1.02f;
    const float len2 = static_cast<float>(p.nx * p.nx + p.ny * p.ny + p.nz * p.nz);
    return len2 >= kLoLen * kLoLen && len2 <= kHiLen * kHiLen;
}

// Every detector check the dispatcher drops (the wrong length or malformed) is counted on one counter, logged at the first
// and each power of two.
void DropDetector(const net::Session::ReliableMessage& msg) {
    static uint64_t s_dropped = 0;
    const uint64_t n = ++s_dropped;
    if ((n & (n - 1)) == 0)
        UE_LOGW("event_feed: a detector check dropped (of %zu bytes or malformed), from slot %d: %llu so far",
                static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot,
                static_cast<unsigned long long>(n));
}

// A child prop's name off the wire: both parts present and within their field.
bool ChildNameWellFormed(const net::WireKey& cls, const net::WireKey& key) {
    return cls.len > 0 && cls.len <= sizeof(cls.data) && key.len > 0 && key.len <= sizeof(key.data);
}

}  // namespace

bool HandlePropDeviceEvent(net::Session& session,
                           const net::Session::ReliableMessage& msg) {
    switch (msg.kind) {
    case net::ReliableKind::FireExtState:
    case net::ReliableKind::FireExtIntent: {
        // FireExtState HOST->ALL, FireExtIntent CLIENT->HOST (coop/props/fireext_sync). Exact length.
        const bool intent = msg.kind == net::ReliableKind::FireExtIntent;
        net::FireExtPayload p{};
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen != sizeof(net::FireExtPayload)) {
            DropFireExt(msg);
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!FireExtWellFormed(intent, p)) {
            DropFireExt(msg);
            break;
        }
        if (intent) ::coop::fireext_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::fireext_sync::OnState(p);
        break;
    }
    case net::ReliableKind::MinerState:
    case net::ReliableKind::MinerIntent: {
        // MinerState HOST->ALL (op 1 to one asker), MinerIntent CLIENT->HOST (coop/props/miner_sync). Exact length.
        const bool intent = msg.kind == net::ReliableKind::MinerIntent;
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen != sizeof(net::MinerPayload)) {
            DropMiner(msg);
            break;
        }
        net::MinerPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!MinerWellFormed(intent, p)) {
            DropMiner(msg);
            break;
        }
        if (intent) ::coop::miner_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::miner_sync::OnState(p);
        break;
    }
    case net::ReliableKind::PropActState: {
        // HOST->ALL (coop/props/prop_act_state), and a client's report of its authored prop's health to the host
        // (prop_act_state::OnReport, which reads a kind whose family takes reports and no other). The wire carries the 8-byte
        // head and `len` bytes after it, so the length is the head's plus `len` (the ShotReport precedent) and `len` is
        // within the cap, and a zero pad; a kind no family owns, or bytes its family refuses, is dropped by the engine.
        constexpr size_t kHead = offsetof(net::PropActStatePayload, bytes);
        net::PropActStatePayload p{};
        const bool toHost = session.role() == net::Role::Host;
        if (msg.payloadLen < kHead || (toHost && (msg.senderPeerSlot <= 0 || msg.senderPeerSlot >= net::kMaxPeers))) {
            UE_LOGW("event_feed: a prop state of %zu bytes from slot %d -- dropping", static_cast<size_t>(msg.payloadLen),
                    msg.senderPeerSlot);
            break;
        }
        std::memcpy(&p, msg.payload, kHead);
        if (p.len > net::kPropActStateMaxBytes || msg.payloadLen != kHead + p.len) {
            UE_LOGW("event_feed: a prop state of %zu bytes does not match its length byte %u from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), static_cast<unsigned>(p.len), msg.senderPeerSlot);
            break;
        }
        std::memcpy(p.bytes, msg.payload + kHead, p.len);
        if (p.eid == 0 || p.eid == ::coop::element::kInvalidId || p.join > 1 || p.pad != 0) {
            UE_LOGW("event_feed: a prop state malformed -- dropping");
            break;
        }
        if (toHost) ::coop::prop_act_state::OnReport(static_cast<uint8_t>(msg.senderPeerSlot), p);
        else ::coop::prop_act_state::OnState(p);
        break;
    }
    case net::ReliableKind::FileWant: {
        // CLIENT->HOST (coop/content_fetch). Exact length; any kind and any 32 bytes: a kind nobody registered is dropped and an
        // id the host does not give out is denied, both tallied by the module. A wrong way or length is dropped and tallied.
        net::FileWantPayload p{};
        if (session.role() != net::Role::Host || msg.payloadLen != sizeof(p)) {
            ::coop::content_fetch::NoteWireRefusal(msg.senderPeerSlot, "a file Want the wrong way or of the wrong length");
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::content_fetch::Id id{};
        std::memcpy(id.data(), p.id, id.size());
        ::coop::content_fetch::OnWant(msg.senderPeerSlot, p.kind, id);
        break;
    }
    case net::ReliableKind::FileDeny: {
        // HOST->ONE CLIENT (coop/content_fetch). Exact length; `why` is one of the three reasons. A file the client has no ask
        // for is tallied by the module that ends the ask; a wrong way, length or reason here.
        net::FileDenyPayload p{};
        if (session.role() != net::Role::Client || msg.payloadLen != sizeof(p)) {
            ::coop::content_fetch::NoteWireRefusal(msg.senderPeerSlot, "a file denial the wrong way or of the wrong length");
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.why > net::kFileDenyWhyMax) {
            ::coop::content_fetch::NoteWireRefusal(msg.senderPeerSlot, "a file denial of an unknown reason");
            break;
        }
        ::coop::content_fetch::Id id{};
        std::memcpy(id.data(), p.id, id.size());
        ::coop::content_fetch::OnDeny(p.kind, id, static_cast<::coop::content_fetch::DenyWhy>(p.why));
        break;
    }
    case net::ReliableKind::ContentListEnd: {
        // HOST->ONE CLIENT (coop/content_policy/host_list): the host has announced every file it offers. From the host, no
        // payload; anything else is dropped and tallied.
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 || msg.payloadLen != 0) {
            ::coop::content_fetch::NoteWireRefusal(msg.senderPeerSlot, "an end of the host's list the wrong way or with a payload");
            break;
        }
        ::coop::content_policy::content_lanes::ListEnd();  // each kind's, a printer model's held while own folders are checked
        break;
    }
    case net::ReliableKind::PictureId:
    case net::ReliableKind::PrinterModelRow:
    case net::ReliableKind::SkinRow:
        // HOST->CLIENTS, a custom content kind's row (coop/content_policy/content_lanes): the kind's module judges the way,
        // the sender, the length and the content, and drops and tallies what fails.
        ::coop::content_policy::content_lanes::Row(msg.kind, msg.senderPeerSlot, session.role() == net::Role::Client,
                                                   msg.payload, msg.payloadLen);
        break;
    case net::ReliableKind::RoombaState:
    case net::ReliableKind::RoombaIntent: {
        // RoombaState HOST->ALL, RoombaIntent CLIENT->HOST (coop/props/roomba_sync). Exact length.
        const bool intent = msg.kind == net::ReliableKind::RoombaIntent;
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen != sizeof(net::RoombaPayload)) {
            UE_LOGW("event_feed: a robot cleaner message the wrong way or of %zu bytes from slot %d -- dropping",
                    static_cast<size_t>(msg.payloadLen), msg.senderPeerSlot);
            break;
        }
        net::RoombaPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.active > 1) {
            UE_LOGW("event_feed: a robot cleaner message malformed -- dropping");
            break;
        }
        if (intent) ::coop::roomba_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::roomba_sync::OnState(p);
        break;
    }
    case net::ReliableKind::GeneratorState:
    case net::ReliableKind::GeneratorIntent: {
        // GeneratorState HOST->ALL, GeneratorIntent CLIENT->HOST.
        const bool intent = msg.kind == net::ReliableKind::GeneratorIntent;
        if (intent != (session.role() == net::Role::Host) || msg.payloadLen < sizeof(net::GeneratorPayload)) {
            UE_LOGW("event_feed: a generator message the wrong way or too short from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        net::GeneratorPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        // A state is op 0 and a client's intent a pour or a press; `_pad` is zero on the wire.
        const bool opFits = intent ? (p.op == net::kGeneratorOpPour || p.op == net::kGeneratorOpPress)
                                   : p.op == net::kGeneratorOpState;
        if (p.active > 1 || !opFits || p._pad[0] != 0 || p._pad[1] != 0 || !std::isfinite(p.fuel)) {
            UE_LOGW("event_feed: generator message malformed -- dropping");
            break;
        }
        if (intent) ::coop::generator_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::generator_sync::OnState(p);
        break;
    }
    case net::ReliableKind::WoodchipperState:
    case net::ReliableKind::WoodchipperIntent: {
        // WoodchipperState HOST->ALL, WoodchipperIntent CLIENT->HOST.
        const bool intent = msg.kind == net::ReliableKind::WoodchipperIntent;
        if (intent != (session.role() == net::Role::Host)) {
            UE_LOGW("event_feed: a woodchipper message the wrong way from slot %d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::WoodchipperPayload)) {
            UE_LOGW("event_feed: woodchipper payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::WoodchipperPayload));
            break;
        }
        net::WoodchipperPayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.active > 1 || p.op > net::kWoodchipperOpSetActive || !std::isfinite(p.fuel)) {
            UE_LOGW("event_feed: woodchipper message malformed -- dropping");
            break;
        }
        if (intent) ::coop::woodchipper_sync::OnIntent(msg.senderPeerSlot, p);
        else ::coop::woodchipper_sync::OnState(p);
        break;
    }
    case net::ReliableKind::MediaDeviceState: {
        // HOST->ALL, or a client's edit to the host: never relayed.
        if (msg.senderPeerSlot < 0 || msg.senderPeerSlot >= net::kMaxPeers) {
            UE_LOGW("event_feed: MediaDeviceState from invalid senderPeerSlot=%d -- dropping", msg.senderPeerSlot);
            break;
        }
        if (msg.payloadLen < sizeof(net::MediaDeviceStatePayload)) {
            UE_LOGW("event_feed: MediaDeviceState payload too short (%zu < %zu)",
                    static_cast<size_t>(msg.payloadLen), sizeof(net::MediaDeviceStatePayload));
            break;
        }
        net::MediaDeviceStatePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.key.len == 0 || p.key.len > sizeof(p.key.data) || !::coop::media_device_sync::InBounds(p)) {
            UE_LOGW("event_feed: MediaDeviceState malformed -- dropping");
            break;
        }
        ::coop::media_device_sync::OnState(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::DetectorPulse: {
        // CLIENT->HOST its detector's check; HOST->ALL one it passed on (coop/props/detector_sync).
        if (msg.payloadLen != sizeof(net::DetectorPulsePayload)) {
            DropDetector(msg);
            break;
        }
        net::DetectorPulsePayload p{};
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!DetectorWellFormed(p)) {
            DropDetector(msg);
            break;
        }
        ::coop::detector_sync::OnPulse(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::ChildPropBreak: {
        // HOST->ALL a level building's own prop broke (coop/props/child_prop_break).
        net::ChildPropBreakPayload p{};
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: ChildPropBreak dropped (role, slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!ChildNameWellFormed(p.cls, p.key)) {
            UE_LOGW("event_feed: ChildPropBreak malformed -- dropping");
            break;
        }
        ::coop::child_prop_break::OnBreak(p);
        break;
    }
    case net::ReliableKind::ChildPropHitAsk: {
        // CLIENT->HOST a swing at one. Never relayed; the judge is coop/player/hit_judge.
        net::ChildPropHitAskPayload p{};
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: ChildPropHitAsk dropped (role, slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (!ChildNameWellFormed(p.cls, p.key) || !std::isfinite(p.damage) || !std::isfinite(p.hitLoc[0]) ||
            !std::isfinite(p.hitLoc[1]) || !std::isfinite(p.hitLoc[2])) {
            UE_LOGW("event_feed: ChildPropHitAsk from slot %d malformed -- dropping", msg.senderPeerSlot);
            break;
        }
        ::coop::child_prop_break::OnHitAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::ChairSeatAsk:
    case net::ReliableKind::ChairSeatState: {
        // A client's ask to the host, or the host's word to a client (coop/player/chair_seat). Never relayed.
        const bool ask = msg.kind == net::ReliableKind::ChairSeatAsk;
        net::ChairSeatPayload p{};
        const bool from = ask ? session.role() == net::Role::Host && msg.senderPeerSlot >= 1 && msg.senderPeerSlot < net::kMaxPeers
                              : session.role() == net::Role::Client && msg.senderPeerSlot == 0;
        if (!from || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: %s dropped (role, slot %d or length %zu)", ask ? "ChairSeatAsk" : "ChairSeatState",
                    msg.senderPeerSlot, static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        if (p.op > (ask ? net::kChairStand : net::kChairRefused) || p.box >= ue_wrap::sit_box::kMaxBoxes ||
            p.slot >= net::kMaxPeers || p.reason >= net::kPropActReasons || (p.eid == 0 && (ask || p.op != net::kChairStand))) {
            UE_LOGW("event_feed: a chair seat message from slot %d malformed -- dropping", msg.senderPeerSlot);
            break;
        }
        if (ask) ::coop::chair_seat::OnAsk(msg.senderPeerSlot, p);
        else ::coop::chair_seat::OnState(p);
        break;
    }
    case net::ReliableKind::BuildPlaceAsk: {
        // CLIENT->HOST a wall or a nail its own tool placed. Never relayed.
        net::BuildPlaceAskPayload p{};
        if (session.role() != net::Role::Host || msg.senderPeerSlot < 1 || msg.senderPeerSlot >= net::kMaxPeers ||
            msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: BuildPlaceAsk dropped (role, slot %d or length %zu)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::build_place::OnAsk(msg.senderPeerSlot, p);
        break;
    }
    case net::ReliableKind::BuildPlaceRefused: {
        // HOST->CLIENT its ask made nothing.
        net::BuildPlaceRefusedPayload p{};
        if (session.role() != net::Role::Client || msg.senderPeerSlot != 0 || msg.payloadLen != sizeof(p)) {
            UE_LOGW("event_feed: BuildPlaceRefused dropped (sender slot %d, %zu bytes)", msg.senderPeerSlot,
                    static_cast<size_t>(msg.payloadLen));
            break;
        }
        std::memcpy(&p, msg.payload, sizeof(p));
        ::coop::build_place::OnRefused(p);
        break;
    }
    case net::ReliableKind::WireAsk:
    case net::ReliableKind::WireBorn:
    case net::ReliableKind::WireCut: {
        // WireAsk CLIENT->HOST, WireBorn HOST->ALL, WireCut both ways. The length here; the module reads the role, the slot
        // and every field.
        const size_t want = msg.kind == net::ReliableKind::WireAsk    ? sizeof(net::WireAskPayload)
                            : msg.kind == net::ReliableKind::WireBorn ? sizeof(net::WireBornPayload)
                                                                      : sizeof(net::WireCutPayload);
        if (msg.payloadLen != want) {
            UE_LOGW("event_feed: a wire message dropped (length %zu, slot %d)", static_cast<size_t>(msg.payloadLen),
                    msg.senderPeerSlot);
            break;
        }
        if (msg.kind == net::ReliableKind::WireAsk) {
            net::WireAskPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            ::coop::wire_sync::OnAsk(msg.senderPeerSlot, p);
        } else if (msg.kind == net::ReliableKind::WireBorn) {
            net::WireBornPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            ::coop::wire_sync::OnBorn(msg.senderPeerSlot, p);
        } else {
            net::WireCutPayload p{};
            std::memcpy(&p, msg.payload, sizeof(p));
            ::coop::wire_sync::OnCut(msg.senderPeerSlot, p);
        }
        break;
    }
    default:
        return false;  // not a device kind -> event_feed tries the next family
    }
    return true;  // a device kind was matched (processed or validation-dropped)
}

}  // namespace coop::event_feed
